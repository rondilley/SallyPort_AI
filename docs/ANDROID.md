# SallyPort on Android

This guide tells you how to port a game to Android and how to install it on a tablet or a phone. The commands are for a Linux host. Section 9 gives the differences for a Windows host.

The result is one APK for each game. The APK contains the translated game code and the game image. It is only for the owner of the game image (OPR-04). Do not supply it to other persons.

## 1. What is necessary

| Item | Value |
|---|---|
| Host | Linux x86-64, or Windows 11 x86-64 |
| Device | Android 8.0 (API level 26) or a newer version, for arm64-v8a, or for armeabi-v7a (32-bit) with the option `--abi armeabi-v7a` |
| Connection | A USB cable that transmits data, and USB debugging |
| Game image | A standard 8K or 16K cartridge, or an XEX file. You must own it. |
| Disk space | Approximately 3 GB for the Android SDK and the NDK |

Root access on the device is not necessary. Android Studio and Gradle are not necessary.

The test devices are:

- a Samsung Galaxy Tab S10 Lite (SM-X400, Android 17, arm64-v8a)
- a projector with Android 14 for TV devices (armeabi-v7a, 4 Cortex-A53 cores at 1.6 GHz, 1 GB of memory, no touchscreen)

No test was done on a phone.

## 2. Prepare the computer (one time)

Do all steps from the root folder of the repository.

1. Do the steps in "Port a game on Linux" in `README.md`. The Android target uses the same port tool. It also uses zig cc, because the co-simulation check runs on the host.
2. Start the install script as your usual user. Do not use `sudo`. The script asks for your password if it must install a package with apt.

   ```
   tools/install_android_linux.sh
   ```

   The script installs these items:
   - OpenJDK 17
   - the Android command-line tools
   - `platform-tools` (adb)
   - `platforms;android-34`
   - `build-tools;34.0.0`
   - `ndk;30.0.16248370`

   The script shows the Android SDK license. Read it and accept it.
3. Add these lines to `~/.bashrc`. Then open a new shell. The last line lets you start `adb` with no path.

   ```
   export ANDROID_HOME="$HOME/Android/Sdk"
   export JAVA_HOME="/usr/lib/jvm/java-17-openjdk-amd64"
   export PATH="$ANDROID_HOME/platform-tools:$PATH"
   ```

4. Build the parts that are the same for all games:

   ```
   python3 tools/build_android_deps.py
   ```

   The output goes into `build/android/`: SDL3 for arm64-v8a and for armeabi-v7a, the Java classes and a signing key.
   After a change to `platform/android/` (for example after a pull), start the script again. It compiles the Java classes again, and it keeps SDL3 and the signing key.
5. Configure the project with the SDK, and build the port tool again:

   ```
   cmake --preset zig-linux-release -DSALLY_ANDROID_SDK="$ANDROID_HOME"
   cmake --build --preset zig-linux-release
   ```

   CMake must show a line that starts with `SallyPort Android target:`. If it does not, refer to section 8.

Keep a copy of `build/android/debug.keystore`. Android accepts an update of an app only if the two APKs have the same key. If the key is not available, you must remove each game from the device before you install a new version.

## 3. Prepare the device (one time)

The names of the menus can be different on your device.

1. Open **Settings > About tablet > Software information**. Tap **Build number** seven times. This shows a new menu for developers.
2. Open **Settings** and then that new menu. Set **USB debugging** to on.
3. On a Samsung device, open **Settings > Security and privacy > Auto Blocker**. Set it to off. Auto Blocker prevents USB debugging.
4. Unlock the device and connect the USB cable.
5. Start `adb devices` on the computer. The device shows a question about this computer. Accept it.
6. Start `adb devices` again. The device must show with the word `device`:

   ```
   List of devices attached
   R5XXXXXXXXX     device
   ```

## 4. Port a game

Connect the device and unlock it. Then start this command. Put the image path in quotation marks, because the file names have spaces and parentheses.

```
build/zig-linux-release/tool/sallyport port "<image>" --target android --device --rec tests/recordings/<game>.rec --out build/ports-android-linux/<game>.apk
```

For example, for Gridrunner:

```
build/zig-linux-release/tool/sallyport port "background/ROMs/Gridrunner (1983)(Human Engineered).bin" --target android --device --rec tests/recordings/gridrunner.rec --out build/ports-android-linux/gridrunner.apk
```

The tool does these steps:

1. It captures the 6502 code and translates it to C, as it does for a Windows or Linux port.
2. It builds a host executable from that C and does the co-simulation check (TC-04).
3. It builds the APK with the NDK compiler, and signs it with the local key.
4. With `--device`, it runs the same checks on the device with a program that has no window (TC-33).

The Gridrunner port took 8 minutes on the owner's Linux computer before the key presses (2026-12-15). A game that reads keys takes longer: 13 ports, 7 at the same time, took approximately 75 minutes (2026-12-16). These ports had no exploration. With it, the Bosconian port took 63 minutes on the Windows computer (2026-12-23). Keep the device connected until the command stops.

The port is good when the last lines are these, and the exit code is 0:

```
co-simulation: pass
Android device: pass
```

These checks do not start the app. Thus, always do section 5 also.

### Options for Android

| Option | Function |
|---|---|
| `--target android` | Makes an APK for arm64-v8a. |
| `--abi armeabi-v7a` | Makes the APK for a device with 32-bit Android. To find the ABI of a device, use `adb shell getprop ro.product.cpu.abilist`. |
| `--serial <id>` | With `--device`: selects the device by its adb serial number. It is necessary if two devices are connected. |
| `--device` | Runs each check on the device that adb finds. Without it, the tool makes the APK with no device connected. |
| `--touch-keyboard`, `--no-touch-keyboard` | Gives the game a KEYS button, which opens an Atari keyboard, or removes it. With no option, the tool gives it to each game that reads the keyboard (section 7). |
| `--explore-rounds N` | The maximum number of exploration cycles (default 16). With 0, the port is faster, but the code of subsequent levels can then stop the game. |
| `--no-keys` | No key presses in the capture. The port is faster, but a key can then stop the game. |
| `--rec <file>` | Adds an input recording to the capture. You can give this option more than one time. |
| `--out <file>.apk` | The output file. Its name is also the name of the app on the device. The tool makes the folder if it is not there. |

In the name of the app, a `_` becomes a space. `README.md` gives the options that are the same for all targets.

### Output files

| File | Content |
|---|---|
| `<game>.apk` | The app. This is the only file that you install. |
| `<game>.apk.report.txt`, `<game>.apk.report.json` | The port report, with the result of each check |
| `<game>.apk.idsig` | A signature file that adb can use for a quicker install |
| `<game>.apk.work/` | The work files: the generated C, the recordings and the test programs |
| `.sallyport-capture/` | The capture database. Keep it, because the next port of the same image uses it again. |

## 5. Install a game and start it

1. Install the APK. The option `-r` replaces an earlier version. The version of the app is the SallyPort version. Android does not install an APK with a lower version code than the installed app.

   ```
   adb install -r build/ports-android-linux/gridrunner.apk
   ```

   The command must show `Success`.
2. On the device, open the app list and tap the name of the game.
3. Make sure that the game shows its picture and that START starts the game.

To install all the games in a folder:

```
for f in build/ports-android-linux/*.apk; do adb install -r "$f"; done
```

Each game is a different app. The package name is `org.sallyport.g` and the first 12 digits of the image SHA-256. This has two results:

- A new port of the same image replaces the earlier app, also if the file name is different.
- Two versions of a game with different images can be on the device at the same time.

To remove a game, hold your finger on its name in the app list and select **Uninstall**. As an alternative, use adb. The package name uses the `image sha256` line of the port report:

```
adb uninstall org.sallyport.g<first 12 digits>
```

## 6. Touch controls

The game runs in landscape. The controls are on the two sides of the picture. A tap on the picture has no function.

| Control | Location | Function |
|---|---|---|
| Joystick | Left side | Put your finger down and move it. |
| FIRE | Right side | Fire button |
| START, SELECT | Top of the left side | Console keys |
| OPTION, RESET | Top of the right side | Console keys |
| [X] | Top right corner of the screen | Closes the game |
| KEYS | Top left corner of the screen | Opens and closes the Atari keyboard. Only a game that reads the keyboard has it. |

### A connected keyboard or game controller

You can connect a keyboard or a game controller to the device with USB or Bluetooth (FR-56a):

- With a keyboard, a game controller or a joystick, no touch controls are shown. The picture uses the full height of the screen. A tap on the screen has no function.
- The picture keeps its correct shape. Thus a wide screen has black areas on the left and right of the picture.
- The controller buttons are the same as in the table for a TV or a projector. To close the game, hold Back for 1.5 seconds.
- You can use more than one controller at the same time. All of them control the Atari joystick 1.
- The keys of a keyboard are the same as on Windows and Linux (refer to the README). Esc closes the game.
- A controller has no Reset key and no Atari keyboard. For these, connect a keyboard also, or disconnect the controller.
- You can connect or disconnect a device during the game. The controls change in less than one second.

### A TV or a projector

A device with no touchscreen shows no touch controls (FR-56b). The picture uses the full screen. Use the remote or a game controller:

| Remote | Controller | Function |
|---|---|---|
| Arrows | D-pad or left stick | Joystick |
| Center | A | Fire button |
| Menu | Start | START |
| Back | Back | SELECT |
| Back, held for 1.5 seconds | Back, held for 1.5 seconds | Closes the game |

### The touch keyboard and the background

When the keyboard is open, the picture becomes smaller, so the keys do not cover it. Shift and Ctrl stay on after a tap, until the next key.

The game and the sound pause when the app goes to the background.

## 7. Games that need special steps

### Games that use the keyboard

The tool finds these games itself. No option is necessary.

1. During the capture, one run presses each Atari key. The tool looks for game code that reads the keyboard.
2. If the game reads the keyboard, the tool does more runs with key presses. It also saves the machine state at 12 points of each capture run. From these points, it presses each key alone, with Shift and with Ctrl, and Break. Thus a key that pauses or stops the game does not hide the code of the other keys.
3. The APK gets the KEYS button.

The output and the port report show the result, for example:

```
keyboard use: KBCODE at $9220
touch keyboard: on
```

The word `possible` in this line tells you that the tool found an instruction that reads a key, but that the game did not run it. The game then gets the keyboard also.

The option `--no-touch-keyboard` removes the keyboard. The option `--touch-keyboard` gives it to each game.

The generated key presses do not know the game. To add a session of your own, use `sallyport play` (refer to "A game that stops on missed code") or the script `tools/make_recording.py --keys`.

### Games with self-modifying code

No special option is necessary. The tool finds this code in the capture and makes a variant for each opcode (FR-49). Examples are Bruce Lee, Zybex and Xevious. Good recordings are important for these games, because the tool translates only the variants that it captured.

### Games that need the Atari OS

With AltirraOS, each game of Ms. Pac-Man starts with two players. `README.md` ("Games that need the Atari OS") gives the cause and the `--os` option.

**Caution: with `--os`, the APK contains the Atari OS ROM.** An install then copies that ROM to the device. The project rule is that no proprietary Atari ROM goes off this computer. Thus the owner must make this decision before the install.

### A game that stops on missed code

If a game gets to code that the tool did not capture, it shows a message and stops. It writes a report with a machine snapshot. To add the code:

1. Read the path of the report in the message. Copy the report to the computer:

   ```
   adb pull "<report path>" build/
   ```

2. Port the game again with the report. Use the same options and the same output folder as before:

   ```
   build/zig-linux-release/tool/sallyport port "<image>" --target android --device --resume-capture build/<report>.sprep --out build/ports-android-linux/<game>.apk
   ```

3. Install the new APK.

On the projector, the stop, the message and `adb pull` operated (2026-12-23). No port was done with a report from a device. The message shows the path that the app used.

You can also play the game on the computer to add code before the port. The session goes into the capture database of the output folder, and the next port uses it:

```
build/zig-linux-release/tool/sallyport play "<image>" --out build/ports-android-linux
```

## 8. Problems and corrections

| Problem | Cause and correction |
|---|---|
| `the tool was built with no Android SDK and NDK` | CMake keeps the SDK path from the first configuration. Do step 5 of section 2 again, with the `-DSALLY_ANDROID_SDK` option. |
| `build/android is not complete` | Start `python3 tools/build_android_deps.py`. |
| `warning: build/android/classes.dex is older than platform/android SallyActivity.java` | A change to the Java source is not in `classes.dex`, for example after a pull. Start `python3 tools/build_android_deps.py`. The script compiles the Java classes again. It keeps SDL3 and the signing key. |
| `install_android_linux.sh: do not run this script with sudo or as root` | Start the script as your usual user. With root, the SDK goes into `/root`. |
| `adb devices` shows no device | Make sure that USB debugging is on and that Auto Blocker is off. Then use a different cable. Some cables transmit no data. |
| `adb devices` shows `unauthorized` | Unlock the device and accept the question about this computer. |
| `adb devices` shows `no permissions` | On Ubuntu, install the package `android-sdk-platform-tools-common`. Then disconnect the cable and connect it again. |
| `adb found no device` during a port | Connect one device with USB. With no `--serial` option, the tool uses only a USB device, and it stops if it finds more than one. |
| `INSTALL_FAILED_UPDATE_INCOMPATIBLE` | The app on the device has a different signing key. Remove the app, then install the APK. |
| `INSTALL_FAILED_NO_MATCHING_ABIS` | The ABI of the APK is not correct for the device. If the device has 32-bit Android, port the game again with `--abi armeabi-v7a`. |
| The report shows `FAIL` for a check | Do not install the APK. Read the line of the run that is not `same` in `<game>.apk.report.txt`. |
| The app closes immediately | Start `adb logcat -d` and look for `dlopen failed` or `FATAL`. |

## 9. Windows host

The Android target first operated on Windows 11 (2026-12-13). The port command is the same, with these differences:

- No install script is available for Windows. Install a JDK 17 and the Android SDK packages of section 2 with `sdkmanager`. Set `ANDROID_HOME` and `JAVA_HOME`.
- Start `python tools/build_android_deps.py`. It uses the CMake and Ninja of Visual Studio.
- Use the `zig-windows-release` preset. The msys CMake does not receive `ANDROID_HOME` and cannot find the NDK. Give it the two paths:

  ```
  cmake --preset zig-windows-release -DSALLY_ANDROID_SDK=C:/<SDK folder> -DSALLY_ANDROID_NDK=C:/<SDK folder>/ndk/30.0.16248370
  ```

- The tool is `build/zig-windows-release/tool/sallyport.exe`.

The `build/android/` folder of one OS does not operate on the other OS. If you move the repository from Windows to Linux, move `build/android/sdl3` and `build/android/sdl3-build` away. Then build them again. Keep the signing key.

The Bosconian APK of 2026-12-23 is the first one from Windows with the exploration. The tool gave it the KEYS button.

## 10. Games on the projector

On 2026-12-23, these games operated on the projector (`--abi armeabi-v7a`):

| Game | TC-04 | TC-33 on the projector | Speed with no input |
|---|---|---|---|
| Asteroids | pass, 11 runs | pass, 11 runs | 60 frames each second |
| Boulder Dash | pass, 11 runs | Only the short port: pass, 5 runs of 1800 frames | 60 frames each second |

Each game uses approximately 80% of one core. Thus a heavier game can be too slow on this device. The speed during play was not measured. No full test of the remote was done.

There is no touch keyboard on this device. Thus, for a game that reads the keyboard, connect a keyboard.

## 11. Games on the test tablet

On 2026-12-14, TC-04 and TC-33 gave a pass for each of these 16 games. Each game showed its picture on the SM-X400:

| Group | Games |
|---|---|
| Cartridges | Asteroids, Galaxian, Gridrunner, Ant-Eater, Defender |
| XEX files | Boulder Dash, Bruce Lee, Choplifter, Mercenary, Miner 2049er, Ms. Pac-Man, Spy Vs Spy, Star Raiders, Super Zaxxon, Xevious, Zybex |

Known limits:

- The owner play test of the XEX games is open.
- The tool finds that 13 of the 16 games read the keyboard. These ports have the keyboard (2026-12-16). Ant-Eater, Ms. Pac-Man and Zybex do not read it.
- Keys that showed an effect on the tablet: Space stops and continues Asteroids, Galaxian and Gridrunner. Esc does this in Super Zaxxon and Spy Vs Spy. `*` changes the number of players in Xevious. Star Raiders reacts to its keys.
- No effect was seen on the tablet at this time in Boulder Dash, Bruce Lee, Choplifter, Defender, Mercenary and Miner 2049er. The tests of these games were short or had no key that is known.
- The Ms. Pac-Man port uses AltirraOS.

On 2026-12-23, TC-04 and TC-33 gave a pass for Bosconian (XEX, `--machine xl`), 12 of 12 runs each. The 12 runs on the SM-X400 took 100 seconds, four at a time. The APK is installed. The tablet was locked at the start of the app, so its picture, sound and speed have no test at this time.

On 2026-12-24, a new port of the five cartridge games gave new APKs on the Windows computer. These APKs have the exploration and the rule of 2026-12-24 for the touch controls (section 6). TC-04 and TC-33 gave a pass for each game. The tablet has these APKs. No person did a play test of these APKs at this time. The XEX games in the table do not have this rule until a new port.
