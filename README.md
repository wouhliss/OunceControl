# OunceControl

Use PlayStation, Xbox, Steam, Stadia, 8BitDo, and other USB or Bluetooth controllers on Nintendo Switch 2 running the **latest kaiHEN release**.

Connect up to **4 controllers at once** (mix and match wired USB, 2.4 GHz dongles, and Bluetooth) with motion controls, button remapping, per-controller profiles, and an on-console setup app. Everything runs in RAM and works off your SD card (`sdmc:/kaihen/controllers/`), without touching your official Joy-Con 2 or Pro Controller 2 pairings.

---

## Supported Controllers

| Controller | Connection | Highlights |
| :--- | :--- | :--- |
| **PS5 DualSense & DualSense Edge** | Wired USB & Bluetooth *(1-sec USB-C pair first)* | Gyro/motion controls, touchpad modes, adaptive trigger presets, lightbar colors, wired 3.5 mm headset audio, Edge rear paddles (`FnL`/`FnR`/`Back L`/`Back R`) |
| **PS4 DualShock 4 (v1 & v2)** | Wired USB & Bluetooth *(1-sec USB-C pair first)* | Gyro/motion controls, touchpad modes, lightbar colors, wired 3.5 mm headset audio |
| **PS3 DualShock 3** | Wired USB | Motion controls, analog triggers, player LEDs |
| **Xbox Series X\|S, Elite 1 & 2, Xbox One S/X** | Wired USB & Bluetooth (BLE) | Battery readout, Share button, Elite rear paddles (`P1–P4`) |
| **Xbox Nano Controller** | Wired USB & Bluetooth (BLE) | Standard gamepad controls, battery readout (Bluetooth), no rumble |
| **Xbox 360 & USB XInput** *(8BitDo 2.4 GHz, GameSir, Flydigi, etc.)* | Wired USB, 2.4 GHz Dongle (XInput mode), Xbox 360 Wireless Receiver (up to 4 pads) | Full analog sticks & triggers, player LEDs |
| **Steam Controller (2026 & 2015)** | 2.4 GHz USB Receiver (up to 4 pads), Wired USB, Bluetooth | Dual trackpad modes (including trackball & Touch Gyro), gyro/motion controls, rear grips |
| **Google Stadia & Generic Bluetooth Pads** *(8BitDo BLE, Backbone, GameSir, MFi)* | Wired USB-C (Stadia) & Bluetooth | Standard gamepad controls, battery readout |

---

## Installation

1. Make sure your Switch 2 is running the **latest kaiHEN release**.
2. Extract **`OunceControl-kaiHEN.zip`** directly to the root of your SD card.

Your SD card should have these files:

```text
sdmc:/
├── README.md
├── kaihen/
│   ├── plugins/
│   │   └── ounce-control.nso          (background controller plugin)
│   └── preload/
│       └── libounce_control_rumble.so (homebrew vibration support)
└── switch/
    └── ounce-control.nro              (setup & customization app)
```

3. Boot into **`kaiHEN`** — the background plugin loads automatically.
4. Launch **`ounce-control.nro`** from **`hbmenu`** (Homebrew Menu) to pair wireless controllers or adjust settings.

---

## How to Pair Controllers

### Wired USB & 2.4 GHz Dongles
Just plug your controller or 2.4 GHz receiver into the Switch 2 Dock or handheld USB-C port. It connects automatically — no pairing step required.

### PS5 DualSense / Edge & PS4 DualShock 4 (Wireless Bluetooth)
1. Open **`ounce-control.nro`** and select **`Pair by USB Cable`**.
2. Plug the controller into your Switch 2 with a USB-C cable until the app says it is paired (takes about 1 second).
3. Keep playing wired, or unplug the cable and press the **`PS`** button to play wirelessly over Bluetooth.
4. After this one-time setup, just press **`PS`** anytime to reconnect wirelessly — even after rebooting.

### Xbox (BLE), Steam Controller, Stadia, & Generic Bluetooth Pads
1. Put your controller into pairing mode:
   - **Xbox Series X|S / Elite 2 / One S:** Hold the top **Sync** button until the Xbox button blinks rapidly.
   - **Steam Controller:** Hold **`Y + Steam`** (or put your 2026 Steam Controller into Bluetooth pairing mode).
   - **Google Stadia:** Hold **`Y + Stadia`** until the light flashes orange.
2. In **`ounce-control.nro`**, select **`Pair Wirelessly`** and wait a few seconds.
3. Once paired, turning the controller on normally will reconnect it automatically.

---

## Using the Companion App (`ounce-control.nro`)

Use **`L` / `R`** (or touch) to switch tabs, and **`ZL` / `ZR`** to switch between connected controllers. Every setting saves automatically to its own per-controller profile on your SD card.

- **Pair:** Pair by USB cable or wirelessly, open **Test Controller** (live stick, deadzone, trigger, button, and touchpad tester), test vibration, switch player slots, or disconnect a controller.
- **Tuning:**
  - **Button Layout:** Switch layout, Match Labels, or Custom.
  - **Stick Curve & Deadzone:** `Linear`, `Precise` (gentler small movements), or `Snappy` (quicker response), plus custom deadzone.
  - **Trigger Sensitivity & Feel:** Adjust L2/R2 actuation point (`5%–90%`), plus DualSense adaptive trigger presets (`Off`, `Click`, `Rigid`).
  - **Vibration:** Adjust strength (`0%–100%`) for homebrew apps and vibration testing.
  - **Motion Aim:** `Off` or `75%–150%` gyro sensitivity.
  - **Touchpad / Trackpad Mode:** `Default` (Split Capture / Switch 2 `C` GameChat on PS5/PS4), `Touch Gyro`, `Camera Aim` / `Trackball`, `Touchscreen` (works even while docked), `4-Corner Keys` / `Hotkeys`, or `Capture Only`.
  - **Lightbar (PS5/PS4):** Pick a color or choose **`Battery`** to show live charge level (green / amber / red).
- **Remap:** Remap all 16 standard buttons, Switch 2 **`C` (GameChat)**, and rear paddles/grips on DualSense Edge, Xbox Elite 1 & 2, and Steam Controllers.
- **System:** Wireless idle auto-sleep (`Off / 10m / 20m / 30m`), forget paired controllers, and reset defaults.

**Couch Power-Off Shortcut:** Hold **`HOME + Minus`** (`PS + Create` or `Xbox + View`) for **3 seconds** on any wireless controller to power it off.

---

## Good to Know & Troubleshooting

- **Supported system version:** 23.0.1 only. On any other version the plugin stays idle and the app shows **Unsupported Firmware**. If you are porting it, create an empty file `sdmc:/kaihen/controllers/allow_any_firmware` to run it anyway.
- **Games on a USB drive (nx2-flow):** don't use OunceControl with them for now. Looking for wired controllers makes the nx2 fork of kaiHEN let go of the drive, and the running game can crash. Games on the SD card are not affected.
- **Sharing files:** `debug.log` hides part of every Bluetooth address and is fine to post. Never share `ble_bonds.bin` or `classic_bonds.bin`: they hold your controllers' pairing keys.
- **Retail game rumble:** Vibration works in homebrew apps and **Test Vibration**, but retail Switch 2 game rumble does not work right now due to a kaiHEN limitation.
- **Waking the Switch 2 from sleep:** Third-party Bluetooth controllers do not wake a sleeping Switch 2. This is intentionally disabled so your official Joy-Con 2, Pro Controller 2, and 8BitDo controllers keep waking the console normally. Wake the Switch 2 with the power button or a Joy-Con, and your paired controllers will reconnect automatically.
- **Testing motion controls (gyro):** Test gyro inside a motion-enabled game (such as *Splatoon 3*, *Zelda*, *Fortnite*, or *Mario Kart*). Nintendo's *System Settings -> Calibrate Motion Controls* screen only responds to official Nintendo controllers.
- **PS5/PS4 won't pair with "Pair Wirelessly":** Use **`Pair by USB Cable`** once (takes 1 second), then unplug and press **`PS`** to play wirelessly over Bluetooth.
- **"Plugin Offline" in the app:** Check that `kaihen/plugins/ounce-control.nso` is in the right folder on your SD card, then reload the plugin or reboot `kaiHEN`.
- **Using 2+ wireless Xbox controllers:** Use Bluetooth LE mode (updated Xbox Series X|S, Elite 2, or One S/X firmware) for the cleanest multi-player connection.
- **Wired PS5/PS4 3.5 mm headset audio:** Plug the controller into USB first, then plug your headset into the controller's 3.5 mm jack.

---

## Building

Every push to `main` is built with the latest libounce and kaiHEN releases by the [Build workflow](.github/workflows/build.yml). Open the run and download **`OunceControl-kaiHEN`**: it unzips straight to the root of the SD card.

To publish a release, set `APP_VERSION` in the [`Makefile`](Makefile), commit, then push the matching tag (`v1.0.2` for `1.0.2`). The [Release workflow](.github/workflows/release.yml) refuses a tag that doesn't match.
