# Security notes

- **Physical access matters.** Wi-Fi passwords and pairing keys are stored unencrypted on the charm. Someone holding it could read them. Erase it before you give it away.
- **Voice link.** The charm and your computer use TLS 1.2 with a random pre-shared key. On a hotspot, that session is wrapped in a second, certificate-checked TLS connection through your relay.
- **Photo services.** `photo_receiver.py` and `vision_server.py` need a key but use plain HTTP and listen on every network interface. Run them only on a home network you trust, and never expose ports 47160 or 47161 to the internet.
- **Relay.** It listens on `127.0.0.1` only. Never forward port 47152.
- **Anyone holding an awake charm can talk to your agent.** There is no voice ID, so be careful about what your agent is allowed to do.
- **Keep these private:** `config.json`, `phone.key`, `photo-vision.json`, `.watch-pair.json`, `~/.config/agent-charm/`, signed shortcuts, and every flash backup. The `.gitignore` covers the ones created in this folder.

Please report vulnerabilities through GitHub's private vulnerability reporting, not a public issue.
