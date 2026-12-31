package ms.contour.scope;

import android.content.Context;
import static ms.contour.scope.HostsVpnService.*;

/** Profile reload and verified rotation on the current VPN service's serialized core queue. */
final class XrayHotRotation {
    private XrayHotRotation() { }

    /** Applies edited hosts rules and DNS servers to the running Xray core without recreating the VPN. */
    static void reload(HostsVpnService service) {
        synchronized (service.reloadLock) {
            XrayRuntime runtime = service.xrayRuntime;
            long ticket = service.sessionTicket;
            if (!service.running || runtime == null || !MODE_XRAY.equals(service.activeMode)) return;
            try {
                service.loadOverrides();
                String runningId = service.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getString("profileId", "");
                boolean direct = runningId.length() == 0;
                XrayProfileStore store = new XrayProfileStore(service);
                XrayProfileStore.Info info = direct ? new XrayProfileStore.Info() : store.info(runningId);
                XrayConfigBuilder.ConfigResult config = service.buildXrayConfig(direct, store, info);
                synchronized (service) {
                    if (!sameRuntime(service,ticket,runtime)) return;
                    VpnControlHealth.reset(service, VpnControlHealth.NONE);
                }
                runtime.reloadCore(config.json);
                synchronized (service) {
                    if (!sameRuntime(service,ticket,runtime)) return;
                    service.refreshTunnelProxy(direct);
                    service.setMessage("XRAY · адреса и DNS обновлены без разрыва VPN · правил: " + config.hostsCount);
                }
                VpnDiagnostics.log(service, "XRAY_HOT_RELOAD", "hosts=" + config.hostsCount + ", dns=" + service.configuredDnsCount());
            } catch (Throwable e) {
                synchronized (service) { if (!sameRuntime(service,ticket,runtime)) return; service.setMessage("XRAY · не удалось применить изменения: " + safeMessage(e)); }
                VpnDiagnostics.log(service, "XRAY_HOT_RELOAD_FAILED", safeMessage(e));
            }
        }
    }

    private static boolean sameRuntime(HostsVpnService service, long ticket, XrayRuntime runtime) {
        return service.sessionTicket == ticket && service.running && service.xrayRuntime == runtime &&
            MODE_XRAY.equals(service.activeMode) && ms.contour.scope.vpn.session.VpnSessionManager.acceptsHostsStart(ticket);
    }

    static boolean current(HostsVpnService service, long ticket, int token, int starting, XrayRuntime runtime) {
        return ticket == service.sessionTicket && starting == service.startRequest && service.isCurrentXraySession(token, runtime)
            && service.acceptsRotation(ticket);
    }

    /** Never change the published/selected profile until the new configuration actually answers. */
    static void rotate(HostsVpnService service, long request, String from, String to, long ticket, int token, int starting) {
        synchronized (service.reloadLock) {
            XrayRuntime runtime = service.xrayRuntime;
            if (runtime == null || !current(service, ticket, token, starting, runtime) ||
                !from.equals(service.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getString("profileId", ""))) {
                service.rejectRotation(request, "Смена отменена: активный профиль изменился");
                return;
            }
            if (service.healthProbe != null) {
                service.rejectRotation(request, "Дождитесь окончания проверки текущего Xray");
                return;
            }
            String original = runtime.currentConfig();
            boolean applied = false;
            try {
                XrayProfileStore store = new XrayProfileStore(service);
                XrayProfileStore.Info candidate = store.info(to);
                if (candidate.id.isEmpty() || original.isEmpty()) throw new IllegalStateException("Профиль Xray недоступен");
                service.loadOverrides();
                XrayConfigBuilder.ConfigResult config = service.buildXrayConfig(false, store, candidate);
                String[] targets = service.rotationTargets();
                if (targets.length == 0) throw new IllegalStateException("Все контрольные адреса исключены правилами прямого маршрута или Hosts");
                if (!current(service, ticket, token, starting, runtime) ||
                    !service.rotationRequested(request, from, to)) return;
                synchronized (service) {
                    if (!current(service,ticket,token,starting,runtime)) return;
                    VpnControlHealth.reset(service, VpnControlHealth.PENDING);
                    service.setMessage("XRAY · смена сервера · контрольное соединение ещё не подтверждено");
                }
                runtime.reloadCore(config.json);
                applied = true;
                long delay = runtime.probeOutbound(targets);
                synchronized (service) {
                    if (!current(service, ticket, token, starting, runtime)) return;
                    final String version = service.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getString("coreVersion", "");
                    final String message = "Смена Xray подтверждена: " + config.profileName + " · контрольный HTTPS через выбранный выход " + delay + " мс";
                    if (!service.confirmRotation(request, message, () -> {
                        store.select(candidate.id);
                        service.markVerified(candidate.id, delay);
                        service.updateState(STATE_ACTIVE, true, MODE_XRAY, message, config.profileName, candidate.id, config.endpoint, version);
                    })) throw new IllegalStateException("Подтверждение кандидата больше не ожидается");
                }
                try { service.updateNotification("XRAY · " + config.profileName + " · контрольное соединение подтверждено"); }
                catch (Exception ignored) { }
            } catch (Throwable error) {
                if (!current(service, ticket, token, starting, runtime)) {
                    service.rejectRotation(request, "Смена прервана новой VPN-сессией");
                    return;
                }
                boolean restored = false;
                try {
                    if (applied) runtime.reloadCore(original);
                    restored = runtime.isRunning();
                } catch (Throwable failure) {
                    VpnDiagnostics.log(service, "XRAY_ROTATION_ROLLBACK_FAILED", safeMessage(failure));
                }
                if (!current(service, ticket, token, starting, runtime)) {
                    service.rejectRotation(request, "Смена прервана новой VPN-сессией");
                    return;
                }
                if (restored) { synchronized (service) { if (current(service,ticket,token,starting,runtime)) {
                    VpnControlHealth.reset(service, VpnControlHealth.NONE); service.setMessage("XRAY · смена не подтверждена · сохранён прежний профиль");
                } } } else service.stopFailedRotation(ticket, token, starting, runtime);
                service.rejectRotation(request, restored
                    ? "Новый профиль не подтверждён; сохранён прежний. " + safeMessage(error)
                    : "Новый профиль не подтверждён; прежний не восстановился");
            }
        }
    }
}
