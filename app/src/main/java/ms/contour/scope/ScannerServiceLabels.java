package ms.contour.scope;

import java.util.Locale;

/** Presentation labels and low-confidence port hints, separate from scanner transport. */
final class ScannerServiceLabels {
    private ScannerServiceLabels() { }
    static String resourceType(Models.PortResult result, boolean publicAddress) {
        String service = result.service.toUpperCase(Locale.US);
        String host = result.hostname == null ? "" : result.hostname.toLowerCase(Locale.US);
        boolean serverNamed = host.contains("vps") || host.contains("server") || host.contains("cloud") || host.contains("node") || host.contains("host");
        if (service.equals("RDP") || service.equals("SSH") || service.equals("VNC")) {
            return publicAddress || serverNamed ? "VPS / удалённый сервер" : "Сервер локальной сети";
        }
        if (service.equals("UDPXY") || service.equals("RTSP")) return "IPTV / медиасервер";
        if (service.equals("SIP")) return "VoIP / SIP-сервер";
        if (service.equals("MQTT") || service.equals("AMQP")) return "Брокер сообщений / IoT";
        if (service.equals("MEMCACHED")) return "Кэш / инфраструктурный сервис";
        if (service.equals("HTTP") || service.equals("HTTPS") || service.equals("TLS")) return "Веб-ресурс / сервер";
        if (service.contains("SMTP") || service.contains("IMAP") || service.contains("POP3")) return "Почтовый сервер";
        if (service.equals("FTP")) return "Файловый сервер";
        if (service.equals("MYSQL") || service.equals("POSTGRESQL") || service.equals("MS SQL") || service.equals("ORACLE")) return "Сервер базы данных";
        if (service.equals("REDIS") || service.equals("ELASTICSEARCH")) return "Инфраструктурный сервис";
        if (service.equals("DNS")) return "DNS-сервер";
        return publicAddress ? "Публичный TCP-ресурс" : "Сетевой узел";
    }

    static String serviceDescription(String service) {
        String value = service.toUpperCase(Locale.US);
        if (value.equals("RDP")) return "Удалённый рабочий стол Windows или совместимый RDP-шлюз";
        if (value.equals("SSH")) return "Защищённое удалённое управление сервером";
        if (value.equals("VNC")) return "Удалённый графический доступ";
        if (value.equals("HTTP")) return "Веб-сервис без TLS";
        if (value.equals("HTTPS")) return "Веб-сервис с TLS";
        if (value.equals("TLS")) return "Сервис использует TLS, прикладной протокол не определён";
        if (value.equals("SMTP")) return "Приём или передача электронной почты";
        if (value.equals("FTP")) return "Передача файлов по FTP";
        if (value.equals("MYSQL")) return "Сервер базы данных MySQL/MariaDB";
        if (value.equals("POSTGRESQL")) return "Сервер базы данных PostgreSQL";
        if (value.equals("REDIS")) return "Хранилище данных Redis";
        if (value.equals("UDPXY")) return "UDP/RTP multicast-to-HTTP relay для IPTV";
        if (value.equals("RTSP")) return "Сервер потокового видео по RTSP";
        if (value.equals("SIP")) return "Сигнальный сервер VoIP/SIP";
        if (value.equals("MQTT")) return "Брокер телеметрии и IoT MQTT";
        if (value.equals("AMQP")) return "Брокер сообщений AMQP";
        if (value.equals("MEMCACHED")) return "Распределённый in-memory кэш Memcached";
        return "Открытый TCP-сервис; назначение уточняется по баннеру и конфигурации владельца";
    }

    static String serviceHint(int port) {
        switch (port) {
            case 20: return "FTP data";
            case 21: return "FTP";
            case 22: return "SSH";
            case 23: return "Telnet";
            case 25: return "SMTP";
            case 53: return "DNS";
            case 80: return "HTTP";
            case 81: return "HTTP-alt / IPTV";
            case 110: return "POP3";
            case 143: return "IMAP";
            case 443: return "HTTPS";
            case 554: return "RTSP";
            case 445: return "SMB";
            case 465: return "SMTPS";
            case 587: return "SMTP submission";
            case 993: return "IMAPS";
            case 995: return "POP3S";
            case 1433: return "MS SQL";
            case 1521: return "Oracle";
            case 1883: return "MQTT";
            case 2375: return "Docker API";
            case 4022: return "udpxy";
            case 5060: return "SIP";
            case 5672: return "AMQP";
            case 3000: return "Web app";
            case 3306: return "MySQL";
            case 3389: return "RDP";
            case 5432: return "PostgreSQL";
            case 5900: return "VNC";
            case 6379: return "Redis";
            case 11211: return "Memcached";
            case 8080: return "HTTP-alt";
            case 8443: return "HTTPS-alt";
            case 9200: return "Elasticsearch";
            default: return "Unknown TCP";
        }
    }

}
