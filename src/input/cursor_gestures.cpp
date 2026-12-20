#include "config/config.h"
#include "input/cursor.h"
#include "input/event_time.h"
#include "input/seat.h"
#include "scene/cairo_buffer.h"
#include "server/server.h"
#include "wlr.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <librsvg/rsvg.h>
#include <linux/input-event-codes.h>
#include <nlohmann/json.hpp>
#include <sstream>

namespace umbriel {
  bool Cursor::beginMiddleScroll(const void* source, wlr_surface* surface, uint32_t time) {
    auto* seat = m_server->seat()->wlr();
    if (!config().input.cursor.middleClickScroll
        || m_scroll.source
        || std::ranges::any_of(m_tools, [source](const auto& state) { return state->tool == source; })
        || !surface
        || !canCaptureInput()
        || seat->pointer_state.focused_surface != surface
        || wlr_seat_pointer_has_grab(seat)
        || (m_server->keyboardModifiers() & ~(WLR_MODIFIER_CAPS | WLR_MODIFIER_MOD2))
        || m_clientCursorShape == "pointer"
        || m_clientCursorShape == "hand2"
        || (m_clientCursorKnown && !m_clientCursorSurface && m_clientCursorShape.empty())) {
      return false;
    }
    if (!m_scrollTimer) {
      m_scrollTimer = wl_event_loop_add_timer(wl_display_get_event_loop(m_server->display()), scrollTick, this);
    }
    const auto& settings = config().input.cursor;
    if (!m_scrollTimer
        || (!settings.middleScrollWindows
            && wl_event_source_timer_update(m_scrollTimer, settings.middleScrollHoldMs) < 0)) {
      return false;
    }
    resetShake();
    m_scroll = {.source = source, .surface = surface, .windows = settings.middleScrollWindows, .press = time};
    if (m_scroll.windows) {
      scrollTick(this);
    }
    return true;
  }

  static void sendScroll(wlr_seat* seat, uint32_t time, wl_pointer_axis axis, double amount) {
    wlr_seat_pointer_notify_axis(
        seat, time, axis, amount, 0, WL_POINTER_AXIS_SOURCE_CONTINUOUS, WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL
    );
  }

  bool Cursor::cancelMiddleScroll() {
    if (!m_scroll.surface) {
      return false;
    }
    const auto dx = m_scroll.x, dy = m_scroll.y;
    const bool follow = m_scroll.windows && (dx || dy) && canCaptureInput();
    endMiddleScroll(monotonicMsec(), false);
    if (follow) {
      warpTo(m_cursor->x + dx, m_cursor->y + dy, true);
    }
    return true;
  }

  void Cursor::endMiddleScroll(uint32_t time, bool click) {
    const auto scroll = m_scroll;
    m_scroll = {.source = scroll.source};
    if (scroll.indicator) {
      wlr_cursor_destroy(scroll.indicator);
    }
    wl_event_source_timer_update(m_scrollTimer, 0);
    auto* seat = m_server->seat()->wlr();
    if (seat->pointer_state.focused_surface == scroll.surface
        && canCaptureInput()
        && !wlr_seat_pointer_has_grab(seat)) {
      if (click && !scroll.active) {
        wlr_seat_pointer_notify_button(seat, scroll.press, BTN_MIDDLE, WL_POINTER_BUTTON_STATE_PRESSED);
        wlr_seat_pointer_notify_frame(seat);
        wlr_seat_pointer_notify_button(seat, time, BTN_MIDDLE, WL_POINTER_BUTTON_STATE_RELEASED);
      }
      if (scroll.horizontal) {
        sendScroll(seat, time, WL_POINTER_AXIS_HORIZONTAL_SCROLL, 0);
      }
      if (scroll.vertical) {
        sendScroll(seat, time, WL_POINTER_AXIS_VERTICAL_SCROLL, 0);
      }
      wlr_seat_pointer_notify_frame(seat);
    }
    if (scroll.active && m_compositorCursorName == "all-scroll") {
      m_compositorOwnsCursor = false;
      m_compositorCursorName.clear();
      applyClientCursor();
    }
  }

  int Cursor::scrollTick(void* data) {
    auto& self = *static_cast<Cursor*>(data);
    auto& scroll = self.m_scroll;
    auto* seat = self.m_server->seat()->wlr();
    const auto now = monotonicMsec();
    if (!scroll.surface) {
      return 0;
    }
    if (!self.canCaptureInput()
        || wlr_seat_pointer_has_grab(seat)
        || seat->pointer_state.focused_surface != scroll.surface) {
      self.endMiddleScroll(now, false);
      return 0;
    }
    if (!scroll.active) {
      scroll.active = true;
      scroll.last = now;
      self.setCompositorCursor("all-scroll");
      // Keep client focus at the anchor. Only the visual pointer follows displacement.
      scroll.indicator = wlr_cursor_create();
      if (scroll.indicator) {
        wlr_cursor_attach_output_layout(scroll.indicator, self.m_server->outputLayout());
      }
    }
    const double seconds = std::min(now - scroll.last, 100u) / 1000.;
    scroll.last = now;
    const auto& settings = config().input.cursor;
    auto axis = [&](double offset, wl_pointer_axis orientation, bool& moving) {
      const double past = std::max(0., std::min(500., std::abs(offset)) - settings.middleScrollDeadZone);
      if (!moving && !past) {
        return false;
      }
      moving = past > 0;
      sendScroll(
          seat, now, orientation,
          std::copysign(
              200 * settings.middleScrollSpeed * seconds * std::pow(past / 100, settings.middleScrollAcceleration),
              offset
          )
      );
      return true;
    };
    bool sent = axis(scroll.x, WL_POINTER_AXIS_HORIZONTAL_SCROLL, scroll.horizontal);
    sent |= axis(scroll.y, WL_POINTER_AXIS_VERTICAL_SCROLL, scroll.vertical);
    if (sent) {
      wlr_seat_pointer_notify_frame(seat);
    }
    wl_event_source_timer_update(self.m_scrollTimer, 8);
    return 0;
  }

  void Cursor::detectShake(uint32_t time) {
    auto& points = m_shakePoints;
    auto first = std::find_if(points.begin(), points.end(), [time](auto p) { return time - p.time < 1000; });
    points.erase(points.begin(), first);
    ShakePoint point{m_cursor->x, m_cursor->y, time};
    if (points.size() >= 2) {
      auto a = points[points.size() - 2], b = points.back();
      // Keep turns, allowing a pixel of jitter on either axis.
      auto sameDirection = [](double x, double y) { return (x >= -1 && y >= -1) || (x <= 1 && y <= 1); };
      if (sameDirection(b.x - a.x, point.x - b.x) && sameDirection(b.y - a.y, point.y - b.y)) {
        points.back() = point;
        return;
      }
    }
    points.push_back(point);
    if (points.size() < 6) {
      return;
    }
    auto prev = points.front();
    double left = prev.x, right = prev.x, top = prev.y, bottom = prev.y, length = 0;
    for (auto p : points) {
      length += std::hypot(p.x - prev.x, p.y - prev.y);
      left = std::min(left, p.x);
      right = std::max(right, p.x);
      top = std::min(top, p.y);
      bottom = std::max(bottom, p.y);
      prev = p;
    }
    const double span = std::hypot(right - left, bottom - top);
    if (span < 100 || length <= 4 * span) {
      return;
    }
    points.clear();
    if (!m_shakeTimer) {
      m_shakeTimer = wl_event_loop_add_timer(wl_display_get_event_loop(m_server->display()), shakeTick, this);
    }
    if (!m_shakeTimer) {
      return;
    }
    m_shakeStart = monotonicMsec();
    m_shakeFrom = m_shakeScale;
    m_shakeTarget = m_shakeTarget == 1 ? 3 : std::min(6.f, m_shakeTarget + 1);
    wl_event_source_timer_update(m_shakeTimer, 1);
  }

  // Render once at peak resolution. During the animation only the destination size changes.
  void Cursor::loadShakeImage(const std::string& name, int size) {
    m_shakeImage = {.name = name, .size = size, .buffer = {}};
    const char* path = std::getenv("XCURSOR_PATH");
    const char* home = std::getenv("HOME");
    std::string roots = path ? path : "~/.icons:~/.local/share/icons:/usr/share/icons:/usr/local/share/icons";
    if (!path && std::getenv("XDG_DATA_HOME")) {
      roots = std::string(std::getenv("XDG_DATA_HOME")) + "/icons:" + roots;
    }
    const auto theme = m_xcursorTheme.empty() ? "default" : m_xcursorTheme;
    std::istringstream paths(roots);
    for (std::string root; std::getline(paths, root, ':');) {
      if (home && root.starts_with("~/")) {
        root.replace(0, 1, home);
      }
      if (root.empty()) {
        continue;
      }
      const auto dir = root + "/" + theme + "/cursors_scalable/" + name + "/";
      std::ifstream metadata(dir + "metadata.json");
      if (!metadata) {
        continue;
      }
      auto frames = nlohmann::json::parse(metadata, nullptr, false);
      if (!frames.is_array() || frames.empty() || !frames.front().is_object()) {
        continue;
      }
      auto& frame = frames.front();
      if (!frame["filename"].is_string()
          || !frame["nominal_size"].is_number()
          || !frame["hotspot_x"].is_number()
          || !frame["hotspot_y"].is_number()) {
        continue;
      }
      const auto file = frame["filename"].get<std::string>();
      const double nominal = frame["nominal_size"].get<double>();
      if (file.contains('/') || !file.ends_with(".svg") || nominal <= 0) {
        continue;
      }
      std::unique_ptr<RsvgHandle, decltype(&g_object_unref)> svg(
          rsvg_handle_new_from_file((dir + file).c_str(), nullptr), g_object_unref
      );
      double w, h;
      if (!svg || !rsvg_handle_get_intrinsic_size_in_pixels(svg.get(), &w, &h)) {
        continue;
      }
      const double scale = size / nominal;
      const double x = frame["hotspot_x"].get<double>() * scale;
      const double y = frame["hotspot_y"].get<double>() * scale;
      const RsvgRectangle bounds{0, 0, std::ceil(w * scale), std::ceil(h * scale)};
      if (!(
              bounds.width <= 1024 && bounds.height <= 1024 && x >= 0 && x < bounds.width && y >= 0 && y < bounds.height
          )) {
        continue;
      }
      auto* surface = cairo_image_surface_create(
          CAIRO_FORMAT_ARGB32, static_cast<int>(bounds.width), static_cast<int>(bounds.height)
      );
      auto* cr = cairo_create(surface);
      const bool ok =
          rsvg_handle_render_document(svg.get(), cr, &bounds, nullptr) && cairo_status(cr) == CAIRO_STATUS_SUCCESS;
      cairo_destroy(cr);
      if (!ok) {
        cairo_surface_destroy(surface);
        continue;
      }
      m_shakeImage.buffer.reset(createCairoBuffer(surface), wlr_buffer_drop);
      m_shakeImage.hotspotX = x;
      m_shakeImage.hotspotY = y;
      return;
    }
  }

  bool Cursor::drawMagnifiedCursor() {
    if (m_cursorHidden
        || !m_xcursorManager
        || (!m_compositorOwnsCursor && m_clientCursorKnown && !m_clientCursorSurface && m_clientCursorShape.empty())) {
      return false;
    }
    if (!wlr_xcursor_manager_load(m_xcursorManager, 1)) {
      return false;
    }
    const std::string name = m_activeXcursorName.empty() ? "default" : m_activeXcursorName;
    auto* cursor = wlr_xcursor_manager_get_xcursor(m_xcursorManager, name.c_str(), 1);
    if (!cursor || !cursor->image_count || !cursor->images[0]->width) {
      return false;
    }
    auto* output = wlr_output_layout_output_at(m_server->outputLayout(), m_cursor->x, m_cursor->y);
    const float peak = std::max(m_shakeFrom, m_shakeTarget) * (output ? output->scale : 1.f);
    const int size = std::clamp(static_cast<int>(std::ceil(peak * m_xcursorSize)), 1, 1024);
    if (m_shakeImage.name != name || m_shakeImage.size != size) {
      loadShakeImage(name, size);
    }
    auto* buffer = m_shakeImage.buffer.get();
    double x = m_shakeImage.hotspotX, y = m_shakeImage.hotspotY;
    if (!buffer) {
      // Themes can return a smaller bitmap than requested. Measure the actual ratio.
      const float tier = std::clamp(std::ceil(peak), 1.f, 12.f);
      auto* image = cursor->images[0];
      if (wlr_xcursor_manager_load(m_xcursorManager, tier)) {
        auto* large = wlr_xcursor_manager_get_xcursor(m_xcursorManager, name.c_str(), tier);
        if (large && large->image_count && large->images[0]->width >= image->width) {
          image = large->images[0];
        }
      }
      buffer = wlr_xcursor_image_get_buffer(image);
      x = image->hotspot_x;
      y = image->hotspot_y;
    }
    if (!buffer) {
      return false;
    }
    const float ratio = buffer->width / (cursor->images[0]->width * m_shakeScale);
    wlr_cursor_set_buffer(m_cursor, buffer, std::lround(x / ratio), std::lround(y / ratio), ratio);
    return true;
  }

  void Cursor::resetShake() {
    m_shakePoints.clear();
    if (m_shakeTarget == 1 && m_shakeScale == 1) {
      return;
    }
    wl_event_source_timer_update(m_shakeTimer, 0);
    m_shakeTarget = m_shakeScale = 1;
    if (m_compositorOwnsCursor) {
      setXcursor(m_compositorCursorName.c_str());
    } else {
      applyClientCursor();
    }
  }

  int Cursor::shakeTick(void* data) {
    auto& self = *static_cast<Cursor*>(data);
    auto now = monotonicMsec();
    if (self.m_shakeTarget > 1 && now - self.m_shakeStart >= 2000) {
      self.m_shakeStart = now;
      self.m_shakeFrom = self.m_shakeScale;
      self.m_shakeTarget = 1;
    }
    float t = std::min(1.f, (now - self.m_shakeStart) / 200.f);
    if (t == 1 && self.m_shakeTarget == 1) {
      self.resetShake();
    } else {
      self.m_shakeScale = std::lerp(self.m_shakeFrom, self.m_shakeTarget, t * (2 - t));
      self.drawMagnifiedCursor();
      wl_event_source_timer_update(self.m_shakeTimer, t == 1 ? 2000 - (now - self.m_shakeStart) : 16);
    }
    return 0;
  }
} // namespace umbriel
