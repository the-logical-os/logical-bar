Name:           logical-bar
Version:        1.3.20
# ALWAYS change this index after rebuilding
Release:        2%{?dist}
Summary:        Pure C++20 top bar and sliding sidebars replicating illogical-impulse

License:        GPL-3.0-or-later

Source0:        %{name}-%{version}.tar.gz

BuildRequires:  cmake >= 3.20
BuildRequires:  gcc-c++
BuildRequires:  ninja-build
BuildRequires:  pkgconfig
BuildRequires:  wayland-devel
BuildRequires:  pkgconfig(logical-ui) >= 1.0
BuildRequires:  pkgconfig(wayland-client)
BuildRequires:  pkgconfig(xkbcommon)
BuildRequires:  pkgconfig(libsystemd)
BuildRequires:  pkgconfig(librsvg-2.0)
BuildRequires:  pkgconfig(gdk-pixbuf-2.0)
BuildRequires:  pkgconfig(libpng)
BuildRequires:  systemd-rpm-macros
BuildRequires:  cmake(nlohmann_json)
BuildRequires:  pkgconfig(wayland-protocols)

Requires:       logical-ui%{?_isa} >= 1.0
Requires:       curl
Requires:       wl-clipboard
Requires:       xdg-utils
Requires:       font(materialsymbolsrounded)
Requires:       font(googlesansflex)

Recommends:     wireplumber
Recommends:     NetworkManager
Recommends:     bluez
Recommends:     brightnessctl
Recommends:     playerctl
Recommends:     translate-shell
Recommends:     cliphist

%description
Standalone pure C++20, Wayland (wlr-layer-shell), Cairo and PangoCairo
implementation of the illogical-impulse top bar and sliding left/right
sidebars on top of logical-ui. Includes bar popups (resources, clock/todo,
battery, weather, screen recording, DBusMenu systray), Android/classic quick
settings with edit mode, quick sliders, notifications, calendar, todo manager,
Pomodoro timer and stopwatch, and translator.

%prep
%autosetup

%build
%cmake -G Ninja
%cmake_build

%install
%cmake_install
install -d -m 0755 %{buildroot}%{_sysconfdir}/%{name}/tiles.d
install -d -m 0755 %{buildroot}%{_datadir}/%{name}/tiles.d
install -Dm644 data/logical-bar.service %{buildroot}%{_userunitdir}/logical-bar.service
mkdir -p %{buildroot}%{_userunitdir}/logical-shell-session.target.wants
ln -s ../logical-bar.service %{buildroot}%{_userunitdir}/logical-shell-session.target.wants/logical-bar.service

%post
%systemd_user_post logical-bar.service

%preun
%systemd_user_preun logical-bar.service

%postun
%systemd_user_postun_with_restart logical-bar.service

%files
%doc README.md API_TODO.md
%{_bindir}/%{name}
%{_datadir}/%{name}/assets/icons
%{_sysconfdir}/logical-settings.d/30-logical-bar.json
%dir %{_sysconfdir}/%{name}
%dir %{_sysconfdir}/%{name}/tiles.d
%dir %{_datadir}/%{name}/tiles.d
%{_userunitdir}/logical-bar.service
%{_userunitdir}/logical-shell-session.target.wants/logical-bar.service

%changelog
* Sun Dec 20 2026 fb24m <hello@fb24m.ru> - 1.0.0-1
- Initial pure C++20/Cairo release of logical-bar with top bar, popups,
  right sidebar, left sidebar, and screenshot test suite
