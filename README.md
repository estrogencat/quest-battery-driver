# Quest Controller Battery for SteamVR

See your Quest controllers' battery levels in SteamVR when you play through **Virtual Desktop**.

Virtual Desktop tells SteamVR how much battery your headset has, but not your controllers. This add-on fills that in, so the battery icons show up in the SteamVR dashboard, the status window and any overlay that reads them (like XSOverlay or OVR Toolkit).

It reads the battery levels from your headset over ADB, the same connection tools like SideQuest use.

> [!NOTE]
> The Quest only reports controller battery in steps of 10%, so you'll see 40%, 50% and so on.

## What you'll need

- A Meta Quest headset (tested on Quest 2) with **developer mode** turned on
- **ADB** on your PC (it's free, the guide below shows you how to get it)
- SteamVR and Virtual Desktop on Windows

## Installing

1. Download the latest zip from the [Releases page](https://github.com/estrogencat/quest-battery-driver/releases).
2. Extract it somewhere it can stay, like `C:\SteamVR Add-ons\quest-battery-driver`. SteamVR loads it from that folder, so don't delete or move it later.
3. Double-click `install.cmd`.
4. Restart SteamVR.

Then follow the setup guide below to connect your headset.

## Setting up wireless ADB

You only need to do most of this once.

### 1. Turn on developer mode

1. Open the **Meta Horizon** app on your phone.
2. Go to **Menu → Devices**, select your headset, then **Headset settings → Developer mode**, and turn it on.
   If it asks you to create a developer account or organization first, follow the steps it shows. It's free.
3. Restart your headset.

### 2. Get ADB

1. Download **SDK Platform-Tools for Windows** from [Google's Android site](https://developer.android.com/tools/releases/platform-tools).
2. Extract the zip so you end up with `C:\platform-tools\adb.exe`.

The add-on will find ADB there by itself. It also finds the copy that comes with SideQuest or Meta Quest Developer Hub, if you have one of those installed.

### 3. Connect your headset

1. Plug your headset into your PC with a USB cable.
2. Put on your headset. When it asks **Allow USB debugging?**, tick **Always allow from this computer** and select **Allow**.
3. In SteamVR, open **Settings → Quest Controller Battery** and select **Find Headset**.
4. Once **Status** says *Connected* (or *Controllers off* if they're asleep), you can unplug the cable.

That's it! The add-on remembers your headset and connects to it over Wi-Fi from now on.

> [!IMPORTANT]
> Your headset turns wireless ADB off whenever it restarts. If **Status** says *Can't reach headset* after a restart, plug it in and select **Find Headset** again.

Want more detail? Meta has an [official guide to ADB over Wi-Fi](https://developers.meta.com/horizon/documentation/native/android/ts-adb/). It's written for developers, but it covers the same steps.

## Settings

You'll find these in **SteamVR Settings → Quest Controller Battery**.

| Setting | What it does |
| --- | --- |
| **Status** | Whether it's connected, or what's stopping it from working. |
| **Left Controller** / **Right Controller** | Each controller's battery level, or *Unavailable* if it's off or asleep. |
| **Find Headset** | If your headset is plugged in with USB, it switches it to wireless and saves its address. If not, it looks for your headset on your network. |
| **Enter Address Manually** | Opens a window on your desktop where you can type in the IP address and port yourself. The port is 5555 unless you changed it. |
| **Setup Guide** | Opens this guide. |
| **Follow Virtual Desktop** | If your headset gets a new IP address, the add-on finds it again through Virtual Desktop's connection. |
| **Check Battery Every** | How often the battery is checked. |

**Status** and the two controller boxes are filled in by the add-on, so changing them yourself doesn't do anything. (They're dropdowns because that's the only way SteamVR lets an add-on show changing information on its settings page.)

The buttons that open things (like **Enter Address Manually**) open on your PC's desktop. If you're in VR, you can see them through Virtual Desktop's desktop view. The address window also shows the address that's currently saved.

## Troubleshooting

**Status says *ADB not installed*.** Follow [Get ADB](#2-get-adb) above. If you keep `adb.exe` somewhere else, you can point the add-on to it by adding `"adb_path": "D:\\path\\to\\adb.exe"` under `driver_quest_battery` in `Steam\config\steamvr.vrsettings` while SteamVR is closed.

**Status says *Can't reach headset*.** Make sure your headset is on and using the same Wi-Fi as your PC. If it was restarted, plug it in and select **Find Headset** again.

**Status says *Allow USB debugging*.** Put on your headset and accept the prompt. If you don't see one, unplug the cable and plug it back in.

**Status says *Headset not on Wi-Fi*.** Connect your headset to the same Wi-Fi network as your PC, then select **Find Headset** again.

**Still stuck?** Run `quest_battery_check.exe` from the zip. It shows what the add-on can see (where ADB is, which devices are connected, and the battery levels) without needing SteamVR.

## Uninstalling

Double-click `uninstall.cmd`, restart SteamVR, then delete the folder.

## Building from source

You'll need Visual Studio 2022 with the **Desktop development with C++** workload.

```
build.cmd
```

The driver is built into `quest_battery\bin\win64`. To try your build, register that folder with SteamVR:

```
"C:\Program Files (x86)\Steam\steamapps\common\SteamVR\bin\win64\vrpathreg.exe" adddriver "%CD%\quest_battery"
```

If your checkout's path is very long, pass a shorter build folder, like `build.cmd C:\temp\qb-build`.

### How it works

The driver doesn't add any devices of its own. Every few seconds it finds the controllers SteamVR already knows about (the ones under the `oculus` tracking system) and sets their battery properties. A background thread runs `adb shell dumpsys OVRRemoteService` and reads the `Battery:` value from each active controller. Controllers whose own driver already reports battery are left alone.

Any adb processes the driver starts are put in a Windows job that closes with SteamVR, even if SteamVR crashes. Otherwise a leftover adb server would make Steam think SteamVR is still running. An adb server you started yourself is never touched.

## License

MIT, see [LICENSE](LICENSE). Includes `openvr_driver.h` from Valve's [OpenVR SDK](https://github.com/ValveSoftware/openvr) (BSD 3-Clause, see `third_party/openvr/LICENSE`).

This project isn't affiliated with Meta, Valve or Virtual Desktop.
