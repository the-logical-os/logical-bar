Name:           logical-bar
Version:        3.0.2
# ALWAYS change this index after rebuilding
Release:        1%{?dist}
Summary:        Pure C++20 top bar and sliding sidebars replicating illogical-impulse

License:        GPL-3.0-or-later

Source0:        %{name}-%{version}.tar.gz

BuildRequires:  cmake >= 3.20
BuildRequires:  gcc-c++
BuildRequires:  ninja-build
BuildRequires:  pkgconfig
BuildRequires:  wayland-devel
BuildRequires:  pkgconfig(logical-toolkit) >= 3.0
BuildRequires:  pkgconfig(wayland-client)
BuildRequires:  pkgconfig(xkbcommon)
BuildRequires:  pkgconfig(libsystemd)
BuildRequires:  pkgconfig(librsvg-2.0)
BuildRequires:  pkgconfig(gdk-pixbuf-2.0)
BuildRequires:  pkgconfig(libpng)
BuildRequires:  systemd-rpm-macros
BuildRequires:  cmake(nlohmann_json)
BuildRequires:  pkgconfig(wayland-protocols)

Requires:       logical-toolkit%{?_isa} >= 3.0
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
%{_bindir}/%{name}
%{_datadir}/%{name}/assets/icons
%{_sysconfdir}/logical-settings.d/30-logical-bar.json
%dir %{_sysconfdir}/%{name}
%dir %{_datadir}/%{name}/tiles.d
%dir %{_datadir}/%{name}/tiles.d
%{_userunitdir}/logical-bar.service
%{_userunitdir}/logical-shell-session.target.wants/logical-bar.service

%changelog
* Tue Dec 29 2026 fb24m - 3.0.0-1
