Name:           hybrisdroid
Summary:        Lightweight per-app Android 14 runtime for Sailfish OS (libhybris)
Version:        0.9.0
Release:        1%{?dist}
License:        BSD-3-Clause
URL:            https://github.com/hemanthh29/hybrisdroid
Source0:        %{name}-%{version}.tar.gz
AutoReqProv:    no
%global __os_install_post %{nil}
%define debug_package %{nil}

Requires:       lxc
Requires:       python3
Requires:       python3-dbus
Requires:       python3-gobject
Requires:       pulseaudio-utils
Requires:       dnsmasq

%description
HybrisDroid runs isolated Android 14 apps as individual Sailfish OS Wayland
windows by reusing the host device's already-installed LineageOS partitions,
isolated binderfs, zero-copy android_wlegl v2 surfaces, and PulseAudio bridges.

%package settings
Summary:        Sailfish OS Settings plugin for HybrisDroid
Requires:       %{name} = %{version}-%{release}
Requires:       jolla-settings

%description settings
Adds Settings -> System -> HybrisDroid with Start/Stop, RAM/IP/app counts,
Sync Tones/Apps, Open Android Settings, and Back/Home/Recents controls.

%prep
%setup -q

%install
rm -rf %{buildroot}
install -d %{buildroot}/home/.hybrisdroid/bin
install -d %{buildroot}/home/.hybrisdroid/profiles
install -d %{buildroot}/home/.hybrisdroid/overlay
install -d %{buildroot}/usr/share/jolla-settings/entries
install -d %{buildroot}/usr/share/jolla-settings/pages/hybrisdroid
install -d %{buildroot}/etc/dbus-1/system.d
install -d %{buildroot}/usr/share/dbus-1/system-services
install -d %{buildroot}/etc/xdg/applications

install -m 0755 container/hybrisdroid-binders %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 container/hybrisdroid-net.sh %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 container/hybrisdroid-setup %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 container/hybrisdroid-start %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 container/hybrisdroid-optimize %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 container/hybrisdroid-uninstall %{buildroot}/home/.hybrisdroid/bin/
install -m 0644 container/hybrisdroid.seccomp %{buildroot}/home/.hybrisdroid/
install -m 0644 profiles/*.conf %{buildroot}/home/.hybrisdroid/profiles/

install -m 0755 bridges/hybrisdroid-audio %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 bridges/hybrisdroid-haptics %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 bridges/hybrisdroid-notif %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 bridges/hybrisdroid-rotation %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 bridges/hybrisdroid-sensors-feed %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 bridges/hybrisdroid-clipboard-sync %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 bridges/hybrisdroid-clipboard %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 bridges/hybrisdroid-watcher %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 bridges/hybrisdroid-launch %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 bridges/hybrisdroid-wm %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 bridges/hybrisdroid-nav %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 bridges/hybrisdroid-app-sync %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 bridges/hybrisdroid-tone-sync %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 bridges/hybrisdroid-install %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 bridges/hybrisdroid-location %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 bridges/hybrisdroid-camera %{buildroot}/home/.hybrisdroid/bin/
install -m 0755 bridges/hybrisdroid-security-audit %{buildroot}/home/.hybrisdroid/bin/
install -d %{buildroot}/home/.hybrisdroid/data/local/tmp
install -m 0755 bridges/hybrisdroid-display-config %{buildroot}/home/.hybrisdroid/data/local/tmp/
install -m 0644 bridges/hybrisdroid-home.apk %{buildroot}/home/.hybrisdroid/data/local/tmp/
install -d %{buildroot}/usr/share/doc/%{name}
install -m 0644 docs/CAMERA.md %{buildroot}/usr/share/doc/%{name}/

install -m 0644 settings/hybrisdroid.json %{buildroot}/usr/share/jolla-settings/entries/
install -m 0644 settings/hybrisdroid.qml %{buildroot}/usr/share/jolla-settings/pages/hybrisdroid/
install -m 0755 settings/hybrisdroid-ctld %{buildroot}/home/.hybrisdroid/bin/
install -m 0644 settings/org.hybrisdroid.Control.conf %{buildroot}/etc/dbus-1/system.d/
install -m 0644 settings/org.hybrisdroid.Control.service %{buildroot}/usr/share/dbus-1/system-services/
install -m 0644 settings/hybrisdroid-installer.desktop %{buildroot}/etc/xdg/applications/

%preun
if [ "$1" -eq 0 ]; then
    /home/.hybrisdroid/bin/hybrisdroid-uninstall --keep-data || true
fi

%files
/home/.hybrisdroid/bin/*
/home/.hybrisdroid/data/local/tmp/*
/home/.hybrisdroid/profiles/*.conf
/home/.hybrisdroid/hybrisdroid.seccomp
/etc/xdg/applications/hybrisdroid-installer.desktop
/usr/share/doc/%{name}/CAMERA.md

%files settings
/usr/share/jolla-settings/entries/hybrisdroid.json
/usr/share/jolla-settings/pages/hybrisdroid/hybrisdroid.qml
/etc/dbus-1/system.d/org.hybrisdroid.Control.conf
/usr/share/dbus-1/system-services/org.hybrisdroid.Control.service
