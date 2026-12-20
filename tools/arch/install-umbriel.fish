function install-umbriel --description 'Build and install umbriel-vyro from ~/umbriel'
    argparse --max-args=0 h/help build-only -- $argv
    or return 2
    if set -q _flag_help
        echo 'install-umbriel [--build-only]'
        echo 'Build the current ~/umbriel tree, including local changes.'
        echo 'By default pacman installs missing dependencies and replaces stock Umbriel.'
        echo 'Use --build-only to package with existing dependencies and skip installation.'
        return 0
    end

    set -l recipe "$HOME/umbriel/tools/arch"
    if not test -f "$recipe/PKGBUILD"
        echo "Missing $recipe/PKGBUILD" >&2
        return 1
    end
    set -l flags --force
    if not set -q _flag_build_only
        set -a flags --syncdeps --install
    end
    set -lx UMBRIEL_LOCAL 1
    command makepkg --dir "$recipe" $flags
end
