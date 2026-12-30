#!/bin/sh
# Lightweight NAT bridge for HybrisDroid LXC container.
# Avoids hard-failing on optional iptables targets (e.g. CHECKSUM) missing on QGKI kernels.
set -eu

BRIDGE_IF="${BRIDGE_IF:-hybrisdroid0}"
BRIDGE_IP="${BRIDGE_IP:-192.168.241.1}"
BRIDGE_NET="${BRIDGE_NET:-192.168.241.0/24}"
DHCP_RANGE="${DHCP_RANGE:-192.168.241.2,192.168.241.254}"
RUN_DIR="/run/hybrisdroid"
PID_FILE="$RUN_DIR/dnsmasq.pid"

ensure_connman_blacklist() {
    # Prevent Sailfish ConnMan from claiming our bridge or container veth pairs
    # as "Wired" Ethernet (which hijacks the default route away from cellular
    # whenever Wi-Fi is turned off).
    [ -d /etc/connman/main.conf.d ] || return 0
    CONF="/etc/connman/main.conf.d/hybrisdroid.conf"
    BASE="$(grep -m1 '^NetworkInterfaceBlacklist' /etc/connman/main.conf 2>/dev/null | cut -d= -f2- | tr -d ' ' || true)"
    for iface in "$BRIDGE_IF" veth; do
        case ",$BASE," in
            *",$iface,"*) ;;
            *) BASE="${BASE:+$BASE,}$iface" ;;
        esac
    done
    DESIRED="[General]
NetworkInterfaceBlacklist = $BASE"
    if [ ! -f "$CONF" ] || [ "$(cat "$CONF" 2>/dev/null)" != "$DESIRED" ]; then
        printf '%s\n' "$DESIRED" > "$CONF"
    fi
}

start_net() {
    ensure_connman_blacklist
    mkdir -p "$RUN_DIR"
    if ! ip link show "$BRIDGE_IF" >/dev/null 2>&1; then
        ip link add name "$BRIDGE_IF" type bridge
    fi
    ip addr replace "${BRIDGE_IP}/24" dev "$BRIDGE_IF"
    ip link set "$BRIDGE_IF" up

    echo 1 > /proc/sys/net/ipv4/ip_forward

    iptables -C INPUT -i "$BRIDGE_IF" -j ACCEPT 2>/dev/null || \
        iptables -I INPUT -i "$BRIDGE_IF" -j ACCEPT
    iptables -C FORWARD -i "$BRIDGE_IF" -j ACCEPT 2>/dev/null || \
        iptables -I FORWARD -i "$BRIDGE_IF" -j ACCEPT
    iptables -C FORWARD -o "$BRIDGE_IF" -j ACCEPT 2>/dev/null || \
        iptables -I FORWARD -o "$BRIDGE_IF" -j ACCEPT
    iptables -t nat -C POSTROUTING -s "$BRIDGE_NET" ! -d "$BRIDGE_NET" -j MASQUERADE 2>/dev/null || \
        iptables -t nat -A POSTROUTING -s "$BRIDGE_NET" ! -d "$BRIDGE_NET" -j MASQUERADE
    # Optional DHCP checksum-fill (not present on many Android QGKI kernels)
    iptables -t mangle -A POSTROUTING -o "$BRIDGE_IF" -p udp --dport 68 -j CHECKSUM --checksum-fill 2>/dev/null || true

    if command -v dnsmasq >/dev/null 2>&1; then
        if [ -f "$PID_FILE" ] && kill -0 "$(cat "$PID_FILE")" 2>/dev/null; then
            :
        else
            dnsmasq \
                --port=0 \
                --conf-file=/dev/null \
                -u nobody \
                --strict-order \
                --bind-interfaces \
                --pid-file="$PID_FILE" \
                --listen-address="$BRIDGE_IP" \
                --dhcp-range="$DHCP_RANGE" \
                --dhcp-option=option:router,"$BRIDGE_IP" \
                --dhcp-option=option:dns-server,"$BRIDGE_IP" \
                --dhcp-lease-max=32 \
                --dhcp-no-override \
                --except-interface=lo \
                --interface="$BRIDGE_IF" \
                --dhcp-leasefile="$RUN_DIR/dnsmasq.leases" \
                --dhcp-authoritative || echo "hybrisdroid-net: dnsmasq skipped (port already in use; static IP 192.168.241.2 active)" >&2
        fi
    else
        echo "hybrisdroid-net: dnsmasq not installed (container can still use static IP 192.168.241.2)" >&2
    fi
    echo "hybrisdroid-net: up ($BRIDGE_IF @ ${BRIDGE_IP}/24)"
}

stop_net() {
    if [ -f "$PID_FILE" ]; then
        kill "$(cat "$PID_FILE")" 2>/dev/null || true
        rm -f "$PID_FILE"
    fi
    iptables -D INPUT -i "$BRIDGE_IF" -j ACCEPT 2>/dev/null || true
    iptables -D FORWARD -i "$BRIDGE_IF" -j ACCEPT 2>/dev/null || true
    iptables -D FORWARD -o "$BRIDGE_IF" -j ACCEPT 2>/dev/null || true
    iptables -t nat -D POSTROUTING -s "$BRIDGE_NET" ! -d "$BRIDGE_NET" -j MASQUERADE 2>/dev/null || true
    iptables -t mangle -D POSTROUTING -o "$BRIDGE_IF" -p udp --dport 68 -j CHECKSUM --checksum-fill 2>/dev/null || true
    ip link set "$BRIDGE_IF" down 2>/dev/null || true
    ip link delete "$BRIDGE_IF" type bridge 2>/dev/null || true
    echo "hybrisdroid-net: down"
}

case "${1:-start}" in
    start) start_net ;;
    stop)  stop_net ;;
    *)     echo "Usage: $0 {start|stop}" >&2; exit 1 ;;
esac
