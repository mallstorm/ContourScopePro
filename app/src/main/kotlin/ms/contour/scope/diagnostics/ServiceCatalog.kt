package ms.contour.scope.diagnostics

/** Public host probes, not a simulation of proprietary app login, messaging or voice. */
internal object ServiceCatalog {
    private fun service(title: String, group: String, vararg hosts: Pair<String, String>) = Service(
        title, group, hosts.map { (host, label) -> requireNotNull(ProbeTarget.parse(host)).copy(label = label) }
    )

    val control = requireNotNull(ProbeTarget.parse("https://example.com/")).copy(label = "Контроль общей связности")
    val all = listOf(
        service("WhatsApp", "Мессенджеры", "web.whatsapp.com" to "Веб-клиент", "v.whatsapp.net" to "Узел регистрации"),
        service("Telegram", "Мессенджеры", "web.telegram.org" to "Веб-клиент", "api.telegram.org" to "Bot API (не MTProto)"),
        service("Viber", "Мессенджеры", "www.viber.com" to "Сайт", "chatapi.viber.com" to "Bot API (не звонки и не доставка сообщений)"),
        service("Signal", "Мессенджеры", "signal.org" to "Сайт", "chat.signal.org" to "Узел чата"),
        service("Messenger", "Мессенджеры", "www.messenger.com" to "Веб-клиент", "edge-mqtt.facebook.com" to "MQTT-хост, проверяется HTTPS, не MQTT"),
        service("Discord", "Мессенджеры", "discord.com" to "Веб/API-хост", "gateway.discord.gg" to "Шлюз событий, без WebSocket"),
        service("VK", "Соцсети", "vk.com" to "Сайт", "api.vk.com" to "API-хост"),
        service("Одноклассники", "Соцсети", "ok.ru" to "Сайт", "api.ok.ru" to "API-хост"),
        service("Facebook", "Соцсети", "www.facebook.com" to "Сайт", "graph.facebook.com" to "API-хост"),
        service("Instagram", "Соцсети", "www.instagram.com" to "Сайт", "i.instagram.com" to "Мобильный API-хост"),
        service("X", "Соцсети", "x.com" to "Сайт", "api.x.com" to "API-хост"),
        service("TikTok", "Соцсети", "www.tiktok.com" to "Сайт"),
        service("YouTube", "Видео", "www.youtube.com" to "Сайт", "i.ytimg.com" to "Превью, не видеопоток"),
        service("RuTube", "Видео", "rutube.ru" to "Сайт"),
        service("Twitch", "Видео", "www.twitch.tv" to "Сайт", "usher.ttvnw.net" to "Хост выдачи плейлистов"),
        service("ChatGPT / Codex", "ИИ", "chatgpt.com" to "Веб / хост Codex", "auth.openai.com" to "Хост входа", "files.oaiusercontent.com" to "Хост файлов", "api.openai.com" to "API-хост"),
        service("Gemini", "ИИ", "gemini.google.com" to "Сайт", "generativelanguage.googleapis.com" to "API-хост"),
        service("Claude", "ИИ", "claude.ai" to "Сайт", "api.anthropic.com" to "API-хост"),
        service("Grok", "ИИ", "grok.com" to "Сайт", "api.x.ai" to "API-хост"),
        service("Copilot", "ИИ", "copilot.microsoft.com" to "Сайт", "api.githubcopilot.com" to "API-хост"),
        service("Google AI Studio", "ИИ", "aistudio.google.com" to "Сайт", "accounts.google.com" to "Вход"),
        service("GitHub", "Разработка", "github.com" to "Сайт", "api.github.com" to "API-хост", "raw.githubusercontent.com" to "Хост файлов"),
        service("Tor / I2P", "Сети", "www.torproject.org" to "Сайт проекта Tor", "geti2p.net" to "Сайт проекта I2P (не проверка подключения к сети)")
    )
}
