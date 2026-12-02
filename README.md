<p align="center">
  <img src="frontend/public/detailed-logo.png" alt="The Paw Unit logo" width="250">
</p>

<h1 align="center">The Software Subteam presents the Smart Mat PU-2101</h1>

> Project proposal: [MakerRepo](https://makerepo.com/project_proposals/620.interactive-dog-mat)

The **Smart Mat PU-2101** is an interactive mat, integrated with a web application, that enables two-way communication between a dog and their owner, who experiences limited mobility and dexterity.

Design for Accessibility is the focus of this project. The design of the final prototype and product must therefore: 
- Be usable comfortably and independently by the client
- Integrate all sub-systems of the mat (electrical, structural, software) without compromising the requirements

The Smart Mat is a direct application of the **Curb Cut Effect**, as it is a universal design. It benefits more than the marginalized group we originally designed and engineered for.

## How It Works

- **Frontend:** A Vite + React web app
- **Connection:** A WebSocket connection over Wi-Fi links the ESP32 and the web app and allows real-time data transfer
- **Firmware:** An Arduino sketch (C++) running on the ESP32. It acts on the app's commands and reads the four pressure pads

## Mat Protocol

The app communicates with the smart mat via Wi-Fi using WebSockets. Each message is one line of text, and the mat's messages have no trailing newline.

| App -> mat | Meaning |
| --- | --- |
| `L1` / `L0` | Lights on / off |
| `C1` / `C0` | Calm mode on / off. In calm mode all lights are dimmer and sounds are quieter (20% of the normal level, or 50% for the recorded clips), each pad plays its own recorded clip (as does the app button of the same colour), and lights travel along the strip once as a slow wave in their usual colour. The lights flash briefly so you can see the change |
| `G1` / `G0` | Game mode on / off. One pad's section of the strip lights up; stepping on that pad plays the "good dog" tune and moves to another. Other lights are paused during the game |
| `S` | Play a friendly sound, with the lights flashing green for as long as the sound lasts |
| `W` | Play a whistle sound, with the lights flashing blue for as long as the sound lasts |
| `P` | Play the "good dog" tune (four rising notes), with the lights flashing red for as long as the tune lasts |
| `F` | Play a double beep, with the lights flashing warm yellow for as long as the sound lasts |
| `O1` / `O0` | Mat on / off. While off, the mat ignores `L`, `C`, `G`, `S`, `W`, `P` and `F`, and the pressure pads do nothing. It starts on, so the pads work without the app |
| `X` | All off |
| `V<0-100>` | Sound volume |
| `B<0-100>` | Light brightness |
| `?` | Report status |

| Mat -> app | Meaning |
| --- | --- |
| `MODEL:<model>` | Mat model (for example `PU-2101`), shown in Settings |
| `POWER:1` / `POWER:0` | Whether the mat is on (sent on connect and whenever it changes) |
| `VOL:<0-100>` | Current volume (sent on connect and after a `V` command) |
| `PLAY:1` / `PLAY:0` | A pressure pad is pressed / none pressed, used for hours played |
| `PAD<1-4>:1` / `PAD<1-4>:0` | Pressure pad 1 to 4 pressed / released |
| `ACTIVE:<0-4>` | Which pad is active (the highest-numbered pressed pad), 0 for none |

The app also understands `BAT:<0-100>` (battery level), but the current firmware doesn't send it.

The mat listens on port 8080 and announces itself as `smartmat.local`.

## Wiring (ESP32)

| Pin | Part |
| --- | --- |
| GPIO 26 | WS2812 LED strip (data in) |
| GPIO 25 | Speaker amplifier (in) |
| GPIO 34 | Pressure pad 1 (yellow) |
| GPIO 35 | Pressure pad 2 (red) |
| GPIO 33 | Pressure pad 3 (green) |
| GPIO 32 | Pressure pad 4 (blue) |

## Getting Started
### Firmware config

1. Install the [Arduino IDE](https://www.arduino.cc/en/software).
2. Add ESP32 support: open the **Boards Manager**, search for **esp32** by Espressif Systems, and install it. This also provides the built-in `WiFi` and `ESPmDNS` libraries.
3. Open the **Library Manager** and install **WebSockets** (by Markus Sattler) and **Adafruit NeoPixel**.
4. Open `arduino/smart_mat/smart_mat.ino`.
5. In the same folder, copy `secrets.example.h` to `secrets.h` and enter your Wi-Fi name and password. The ESP32 only works with 2.4 GHz Wi-Fi. `secrets.h` is ignored by git, so your password is never committed.
6. Select your ESP32 board (a classic ESP32, since the speaker output uses the built-in DAC on GPIO 25) and its port, then click **Upload**.
7. Open the **Serial Monitor** at 115200 baud. Once the mat connects to Wi-Fi, it prints its IP address and its `smartmat.local` name. You'll need one of them to connect from the app.

### Webapp local setup
1. Ensure your smart mat is running and connected to the same Wi-Fi network.
2. Navigate to the frontend subfolder:
```
cd frontend
```

3. (Only do this once) Install dependencies and start the app:
```
npm install
```

4. Run the application:
```
npm run dev
```

5. Open the app at http://localhost:5173/ in your browser, click **Connect via Wi-Fi**, and enter the mat's IP address or `smartmat.local`.

## Sound Credits

The calm mode recordings come from [Freesound](https://freesound.org) and are released under [Creative Commons 0](https://creativecommons.org/publicdomain/zero/1.0/). Each was trimmed, faded and converted to 16000 Hz, 8-bit mono. The copies are in `arduino/smart_mat/sounds`.

| File | Original sound | Author |
| --- | --- | --- |
| `mallet.wav` | [increasing chromatic mallet-like effect with reverb](https://freesound.org/s/803587/) | Slopes |
| `princess.wav` | [Princess Sound](https://freesound.org/s/195932/) | 0banana0 |
| `glissando.wav` | [glissando_xylophone](https://freesound.org/s/823182/) | HappyPizzaBread |
| `celesta.wav` | [Celesta Chime Descending](https://freesound.org/s/879801/) | Qvantor |

---

<div align="center">
    Built as part of <b>GNG2101 (Product Development for Engineers and Computer Scientists)</b>, Fall 2026
</div>