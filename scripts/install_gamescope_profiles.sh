#!/usr/bin/env bash
# Install optional host-side Gamescope launchers for lower-resolution play.

set -Eeuo pipefail

script_dir="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
project_root="$(cd -P -- "${script_dir}/.." && pwd)"
data_home="${XDG_DATA_HOME:-${HOME}/.local/share}"
bin_dir="${HOME}/.local/bin"
applications_dir="${data_home}/applications"
launcher="${bin_dir}/mocktail-gamescope"

install -Dm755 "${project_root}/packaging/gamescope/mocktail-gamescope" \
  "${launcher}"
install -d -m755 "${applications_dir}"

install_desktop_entry() {
  local title="$1"
  local desktop_file="${applications_dir}/space.bigrat.mocktail.gamescope.desktop"
  cat >"${desktop_file}" <<EOF
[Desktop Entry]
Type=Application
Name=Mocktail (${title})
GenericName=Roblox Player
Comment=Configure resolution and play Roblox in Gamescope
Exec="${launcher}" --app-id space.bigrat.mocktail.build
TryExec=${launcher}
Icon=space.bigrat.mocktail.build
StartupWMClass=space.bigrat.mocktail.build
Categories=Game;
Terminal=false
EOF
  chmod 644 "${desktop_file}"
}

install_desktop_entry Gamescope
rm -f -- \
  "${applications_dir}/space.bigrat.mocktail.720p.desktop" \
  "${applications_dir}/space.bigrat.mocktail.540p.desktop" \
  "${applications_dir}/space.bigrat.mocktail.480p.desktop"

settings_file="${applications_dir}/space.bigrat.mocktail.settings.desktop"
cat >"${settings_file}" <<EOF
[Desktop Entry]
Type=Application
Name=Mocktail Render Settings
GenericName=Roblox Player
Comment=Choose render resolution, output size, and upscaling before launching Roblox
Exec="${launcher}" --app-id space.bigrat.mocktail.build --configure
TryExec=${launcher}
Icon=space.bigrat.mocktail.build
StartupWMClass=space.bigrat.mocktail.build
Categories=Game;
Terminal=false
EOF
chmod 644 "${settings_file}"

# Remove launchers left by earlier development builds of this installer.
rm -f -- \
  "${applications_dir}/space.bigrat.mocktail.dev.desktop" \
  "${applications_dir}/space.bigrat.mocktail.dev-720p.desktop" \
  "${applications_dir}/space.bigrat.mocktail.dev-settings.desktop"

if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database -q "${applications_dir}" || true
fi

printf 'Installed optional Gamescope profiles:\n'
printf '  Game launcher: %s\n' "${applications_dir}/space.bigrat.mocktail.gamescope.desktop"
printf '  Settings:     %s\n' "${settings_file}"
printf 'Normal Mocktail launch is unchanged. Gamescope must be installed on the host.\n'
