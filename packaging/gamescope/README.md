# Gamescope touchpad scroll workaround

The user-local `gamescope-mocktail` binary was built from Gamescope 3.17.0 with
the three patches in `patches/`. They forward locked-pointer scrolling and
finger-source touchpad scrolling. The diagnostic trace patch is deliberately
not part of this release build. It is a stripped Release binary with OpenVR
and Gamescope's tests disabled.

To reproduce against the 3.17.0 tag, apply the first two patches with `git am`,
then apply `0003-wayland-forward-touchpad-finger-scroll.patch` with `git apply`.
Build with Meson Release settings. Keep this as a Mocktail-specific user-local
binary so the distribution Gamescope package remains available for rollback.

The launcher uses `~/.local/bin/gamescope-mocktail` when present and otherwise
falls back to the system `gamescope` command.
