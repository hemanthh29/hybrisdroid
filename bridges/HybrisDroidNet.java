/*
 * HybrisDroid Live Network Transport Mirror (Wi-Fi <-> Cellular)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Reads Sailfish OS's active default-route transport from:
 *   /data/local/tmp/hybrisdroid_wifi.json
 * (maintained by host `hybrisdroid-wifi-scan daemon`)
 * and registers a matching Android NetworkAgent (TRANSPORT_WIFI or
 * TRANSPORT_CELLULAR) layered over eth0's live ConnectivityService Network
 * so Android apps accurately see Wi-Fi vs Mobile Data without disrupting eth0.
 */

import android.content.Context;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkAgent;
import android.net.NetworkAgentConfig;
import android.net.NetworkCapabilities;
import android.net.NetworkProvider;
import android.net.NetworkRequest;
import android.net.NetworkScore;
import android.net.wifi.SupplicantState;
import android.net.wifi.WifiInfo;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.io.FileInputStream;
import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;
import java.util.Collections;

public final class HybrisDroidNet {
    private static final String TAG = "hybrisdroid-net";
    private static final String JSON_PATH = "/data/local/tmp/hybrisdroid_wifi.json";
    private static final long POLL_MS = 3000L;

    private final Context ctx;
    private final Looper looper;
    private final ConnectivityManager cm;
    private final NetworkProvider provider;
    private final ConnectivityManager.NetworkCallback ethCallback;
    private volatile Network ethNetwork;
    private NetworkAgent currentAgent;
    private String currentTransport = "";
    private String currentLabel = "";

    private HybrisDroidNet(Context ctx, Looper looper) {
        this.ctx = ctx;
        this.looper = looper;
        this.cm = ctx.getSystemService(ConnectivityManager.class);
        this.provider = new NetworkProvider(ctx, looper, "HybrisDroidNet");
        this.cm.registerNetworkProvider(this.provider);
        // Keep EthernetNetworkFactory alive even when our mirror agent wins
        // the default network request, so eth0 stays up as the underlying link.
        NetworkRequest ethReq = new NetworkRequest.Builder()
                .addTransportType(NetworkCapabilities.TRANSPORT_ETHERNET)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
                .build();
        this.ethCallback = new ConnectivityManager.NetworkCallback() {
            @Override
            public void onAvailable(Network network) {
                ethNetwork = network;
            }
            @Override
            public void onLost(Network network) {
                if (network.equals(ethNetwork)) {
                    ethNetwork = null;
                }
            }
        };
        this.cm.requestNetwork(ethReq, this.ethCallback, new Handler(looper));
    }

    private void shutdown() {
        if (currentAgent != null) {
            try { currentAgent.unregister(); } catch (Throwable ignored) {}
            currentAgent = null;
        }
        try { cm.unregisterNetworkCallback(ethCallback); } catch (Throwable ignored) {}
        try { cm.unregisterNetworkProvider(provider); } catch (Throwable ignored) {}
    }

    private static Context getSystemContext() throws Exception {
        Class<?> atCls = Class.forName("android.app.ActivityThread");
        Method sysMain = atCls.getMethod("systemMain");
        Object at = sysMain.invoke(null);
        return (Context) atCls.getMethod("getSystemContext").invoke(at);
    }

    private static class TransportInfo {
        String transport = "";
        String label = "";
        String bssid = "";
        String wpaState = "";
        int rssi = -55;
        int freq = 0;
        int txMbps = 0;
        int rxMbps = 0;
    }

    private static TransportInfo readTransport() {
        TransportInfo info = new TransportInfo();
        File f = new File(JSON_PATH);
        if (!f.exists() || f.length() == 0) return info;
        try (FileInputStream fis = new FileInputStream(f)) {
            byte[] buf = new byte[(int) Math.min(f.length(), 16384)];
            int n = fis.read(buf);
            if (n <= 0) return info;
            JSONObject obj = new JSONObject(new String(buf, 0, n, StandardCharsets.UTF_8));
            info.transport = obj.optString("transport", "").trim().toLowerCase();
            if ("wifi".equals(info.transport)) {
                JSONObject conn = obj.optJSONObject("connected");
                if (conn != null) {
                    info.label = conn.optString("ssid", "");
                    info.bssid = conn.optString("bssid", "");
                    info.wpaState = conn.optString("wpa_state", "");
                    info.freq = conn.optInt("freq", 0);
                    info.rssi = conn.optInt("rssi", info.rssi);
                    info.txMbps = conn.optInt("tx_mbps", 0);
                    info.rxMbps = conn.optInt("rx_mbps", 0);
                }
                if (!info.bssid.isEmpty() && (conn == null || !conn.has("rssi"))) {
                    JSONArray nets = obj.optJSONArray("networks");
                    if (nets != null) {
                        for (int i = 0; i < nets.length(); i++) {
                            JSONObject net = nets.optJSONObject(i);
                            if (net != null && info.bssid.equalsIgnoreCase(net.optString("bssid", ""))) {
                                info.rssi = net.optInt("rssi", info.rssi);
                                break;
                            }
                        }
                    }
                }
            } else if ("cellular".equals(info.transport)) {
                info.label = obj.optString("carrier", "");
            }
            return info;
        } catch (Throwable t) {
            return info;
        }
    }

    private Network findEthernetNetwork() {
        try {
            Network[] nets = cm.getAllNetworks();
            for (Network net : nets) {
                NetworkCapabilities nc = cm.getNetworkCapabilities(net);
                if (nc != null && nc.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)
                        && nc.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)) {
                    return net;
                }
            }
        } catch (Throwable t) {
            Log.w(TAG, "findEthernetNetwork failed: " + t);
        }
        return null;
    }

    private void sync() {
        TransportInfo info = readTransport();
        String transport = info.transport;
        if (!"wifi".equals(transport) && !"cellular".equals(transport)) {
            if (currentAgent != null) {
                try { currentAgent.unregister(); } catch (Throwable ignored) {}
                currentAgent = null;
                currentTransport = "";
                Log.i(TAG, "unregistered mirror agent (transport=" + transport + ")");
            }
            return;
        }
        Network ethNet = ethNetwork != null ? ethNetwork : findEthernetNetwork();
        if (ethNet == null) {
            return;
        }
        if (transport.equals(currentTransport) && info.label.equals(currentLabel) && currentAgent != null) {
            currentAgent.setUnderlyingNetworks(Collections.singletonList(ethNet));
            return;
        }
        if (currentAgent != null) {
            try { currentAgent.unregister(); } catch (Throwable ignored) {}
            currentAgent = null;
        }

        boolean isWifi = "wifi".equals(transport);
        int androidTransport = isWifi
                ? NetworkCapabilities.TRANSPORT_WIFI
                : NetworkCapabilities.TRANSPORT_CELLULAR;
        int upKbps = (isWifi && info.txMbps > 0) ? info.txMbps * 1000 : 100000;
        int dnKbps = (isWifi && info.rxMbps > 0) ? info.rxMbps * 1000 : 100000;
        NetworkCapabilities.Builder ncb = new NetworkCapabilities.Builder()
                .addTransportType(androidTransport)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_RESTRICTED)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_TRUSTED)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_ROAMING)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_CONGESTED)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VCN_MANAGED)
                .setLinkUpstreamBandwidthKbps(upKbps)
                .setLinkDownstreamBandwidthKbps(dnKbps);
        if (isWifi) {
            ncb.addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED);
            WifiInfo.Builder wb = new WifiInfo.Builder()
                    .setNetworkId(1)
                    .setRssi(info.rssi);
            if (!info.label.isEmpty()) {
                wb.setSsid(info.label.getBytes(StandardCharsets.UTF_8));
            }
            if (!info.bssid.isEmpty()) {
                wb.setBssid(info.bssid);
            }
            int linkSpeed = info.txMbps > 0 ? info.txMbps : info.rxMbps;
            if (linkSpeed > 0) {
                wb.setCurrentSecurityType(WifiInfo.SECURITY_TYPE_PSK);
            }
            WifiInfo wi = wb.build();
            try {
                if (info.freq > 0) {
                    wi.getClass().getMethod("setFrequency", int.class).invoke(wi, info.freq);
                }
            } catch (Throwable ignored) {}
            try {
                Method mSup = wi.getClass().getMethod("setSupplicantState", SupplicantState.class);
                mSup.invoke(wi, SupplicantState.COMPLETED);
            } catch (Throwable ignored) {}
            try {
                if (linkSpeed > 0) {
                    wi.getClass().getMethod("setLinkSpeed", int.class).invoke(wi, linkSpeed);
                    wi.getClass().getMethod("setTxLinkSpeedMbps", int.class).invoke(wi,
                            info.txMbps > 0 ? info.txMbps : linkSpeed);
                    wi.getClass().getMethod("setRxLinkSpeedMbps", int.class).invoke(wi,
                            info.rxMbps > 0 ? info.rxMbps : linkSpeed);
                }
            } catch (Throwable ignored) {}
            ncb.setTransportInfo(wi);
            ncb.setSignalStrength(info.rssi);
        }

        NetworkCapabilities nc = ncb.build();
        LinkProperties lp = cm.getLinkProperties(ethNet);
        if (lp == null) lp = new LinkProperties();
        NetworkScore score = new NetworkScore.Builder()
                .setLegacyInt(100)
                .setTransportPrimary(true)
                .build();
        NetworkAgentConfig cfg = new NetworkAgentConfig.Builder()
                .setExplicitlySelected(true)
                .setUnvalidatedConnectivityAcceptable(true)
                .setLegacyType(isWifi ? ConnectivityManager.TYPE_WIFI : ConnectivityManager.TYPE_MOBILE)
                .setLegacyTypeName(isWifi ? "WIFI" : "MOBILE")
                .setLegacyExtraInfo(info.label)
                .build();

        NetworkAgent agent = new NetworkAgent(
                ctx, looper, "HybrisDroid-" + transport, nc, lp, score, cfg, provider) {};
        agent.register();
        agent.setUnderlyingNetworks(Collections.singletonList(ethNet));
        agent.markConnected();

        currentAgent = agent;
        currentTransport = transport;
        currentLabel = info.label;
        Log.i(TAG, "registered mirror NetworkAgent transport=" + transport
                + " label=" + info.label + " underlying=" + ethNet);
    }

    public static void main(String[] args) {
        try {
            Looper.prepareMainLooper();
            Looper looper = Looper.myLooper();
            Context ctx = getSystemContext();
            HybrisDroidNet mirror = new HybrisDroidNet(ctx, looper);
            Runtime.getRuntime().addShutdownHook(new Thread(mirror::shutdown, "hdnet-shutdown"));
            Handler h = new Handler(looper);
            Runnable tick = new Runnable() {
                @Override
                public void run() {
                    try {
                        mirror.sync();
                    } catch (Throwable t) {
                        System.err.println("hybrisdroid-net sync failed: " + t);
                        t.printStackTrace(System.err);
                    }
                    h.postDelayed(this, POLL_MS);
                }
            };
            h.post(tick);
            System.out.println("HybrisDroidNet started (watching " + JSON_PATH + ")");
            Log.i(TAG, "HybrisDroidNet started (watching " + JSON_PATH + ")");
            Looper.loop();
        } catch (Throwable t) {
            System.err.println("HybrisDroidNet fatal: " + t);
            t.printStackTrace(System.err);
            Log.e(TAG, "fatal", t);
            System.exit(1);
        }
    }
}
