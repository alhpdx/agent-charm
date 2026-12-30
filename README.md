# Agent Charm

A pocket charm that lets you talk to your own AI agent. It has a pair of expressive eyes, a push-to-talk button, and works at home or over your phone's hotspot.

![Nine expressions drawn by the firmware](docs/eyes.png)

*Eye pixels come from the firmware's own renderer. The round bezel is illustrated.*

## What it does

- **Push to talk.** Hold A, speak, release. The microphone is off unless you are holding A.
- **Your agent.** The example connects to any OpenAI-compatible chat API, local or hosted. Swap one function to use something else.
- **Quiet mode.** Swipe left and replies appear as text instead of sound.
- **Photos.** Share a picture from an iPhone, see it on the charm, and ask about it out loud.
- **Home and hotspot.** Hold B to choose between two saved networks.

Speech to text, text to speech and photo questions run on your own computer. What you say goes to whichever agent you configure.

## How it fits together

```mermaid
flowchart LR
  C[Charm] -- home Wi-Fi, TLS-PSK --> V[voice.py on your Mac]
  C -- hotspot, WSS --> T[Your tunnel] --> R[relay/bridge.py] --> V
  V --> A[Your agent]
  P[iPhone Shortcut] --> Q[photo_receiver.py] --> V
  V --> M[vision_server.py]
```

## You need

- [M5Stack StopWatch (C152)](https://docs.m5stack.com/en/core/StopWatch) and a USB-C **data** cable
- An Apple silicon Mac that stays on. Speech uses MLX, so other computers need a different speech backend.
- Python 3.12 for speech, plus Python 3.13 or later on your PATH for the encrypted link
- `arduino-cli` with ESP32 core 4.0.0, M5Unified 0.3.1 and M5GFX 0.3.1

## 1. Build the firmware

For hotspot use, first set your relay's host name in `firmware/AgentCharm/config.h`.

```sh
arduino-cli core install esp32:esp32@4.0.0 --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli lib install --no-deps M5GFX@0.3.1 M5Unified@0.3.1
FQBN=esp32:esp32:esp32s3:FlashSize=16M,FlashMode=dio,PSRAM=opi,PartitionScheme=custom,USBMode=hwcdc,CDCOnBoot=cdc
arduino-cli compile --fqbn "$FQBN" --build-property compiler.cpp.extra_flags=-DBOARD_ID=30 \
  --build-property upload.maximum_size=5177344 --build-path build firmware/AgentCharm
```

**Back up the whole device before you flash it.** Uploading replaces the factory app.

```sh
pip install esptool
esptool --chip esp32s3 --port /dev/cu.usbmodemXXXX read-flash 0 0x1000000 factory-backup.bin
arduino-cli upload --fqbn "$FQBN" --port /dev/cu.usbmodemXXXX --input-dir build firmware/AgentCharm
```

A backup of a paired charm contains your Wi-Fi passwords. Never share one.

## 2. Set up voice

```sh
cd host
python3.12 -m venv .venv && .venv/bin/pip install -r requirements.txt
cp config.example.json config.json     # set url and model
export AGENT_API_KEY=...               # only if your agent needs a key
.venv/bin/python setup_charm.py pair   # over USB
.venv/bin/python voice.py              # downloads the speech models the first time
```

Give your computer a fixed address on your home network. The charm remembers it.

## 3. Use it

| Control | Action |
|---|---|
| Hold A | Talk |
| Short press B | Sleep or wake |
| Hold B | Choose Home or Hotspot |
| Swipe up or down | Volume |
| Swipe left or right | Quiet mode on or off |

Home or Hotspot is a preference, not a lock. If your choice is unavailable, the charm tries the other one.

## 4. Photos (optional)

```sh
cd host
(umask 077; openssl rand -hex 24 > phone.key)
.venv/bin/pip install mlx-vlm
VISION_MODEL=/path/to/model .venv/bin/python vision_server.py   # any vision model mlx-vlm supports
.venv/bin/python photo_receiver.py                              # in another terminal
(umask 077; cp photo-vision.example.json photo-vision.json)     # paste the key from phone.key
.venv/bin/python make_shortcut.py your-mac.local
shortcuts sign --mode people-who-know-me --input unsigned.shortcut --output "Send to Charm.shortcut"
```

Open the signed shortcut to add it, then use it from the iPhone share sheet. **The shortcut contains your key, so do not post it.** `VISION_TEMPLATE` and `VISION_PREFIX` pass model-specific chat template options.

Sending photos works on your home network only. Asking about the last photo also works away from home. Close the photo before you hold A to ask about it.

## 5. Hotspot (optional)

The charm reaches home through a small relay behind a tunnel you control, such as Cloudflare Tunnel. No router ports are opened.

```sh
cd relay
sh setup.sh 192.168.1.2 charm.example.com   # your computer's address, your host name
sh agent.sh start
```

Point your tunnel's host name at `http://127.0.0.1:17852`, then save the hotspot over USB:

```sh
cd ../host && .venv/bin/python setup_charm.py hotspot
```

On an iPhone, turn on **Allow Others to Join** and **Maximize Compatibility**. The charm only uses 2.4 GHz Wi-Fi.

## Use a different agent

Replace `ask()` in `host/agent.py`. It gets the conversation as a list of strings and returns the reply:

```python
def ask(turns, session_id=None):
    return {"reply": "Hello.", "mood": "joy", "model": "my-agent"}
```

## Tests

```sh
pip install numpy pillow -r relay/requirements.txt
python3.13 tests/test_voice.py     # a pretend charm over the real encrypted link
python3.13 tests/test_photos.py
python3.13 tests/test_network.py   # needs a C++ compiler
python3.13 -I tests/test_relay.py  # needs openssl
```

## Status

This is a cleaned-up version of a working personal build. The original runs on a real charm. This public copy compiles and passes the tests above, but **it has not been flashed to a device or set up from scratch with these steps yet**. Speech and agent models are replaced with stand-ins in the tests. Reports and fixes are welcome.

See [SECURITY.md](SECURITY.md) before you put it on a network. Not affiliated with M5Stack.

## License

[MIT](LICENSE)
