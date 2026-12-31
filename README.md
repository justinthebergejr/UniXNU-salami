# iOS on the OnePlus 11

Real iOS 27.0.1, running directly on a OnePlus 11. It isn't an emulator, a launcher or a theme: Apple's own kernel (XNU, built from
the source Apple publishes) starts on the phone, with drivers written for the OnePlus's hardware, and runs the iOS from an iPhone 16 Pro
Max.

It boots to the Home Screen and does a lot of what you'd expect: touch, Wi-Fi, sound, apps. It is still an experiment, and it
can't make calls or use the camera.

> [!CAUTION]
>
> - **Use a spare phone.** Installing erases everything on the Android side.
> - **Don't put anything private on it.** Most of iOS's security is switched off to make this work.
> - **It comes with no warranty or support.** You could end up having to repair the phone's software yourself.

**[What works](#what-works)** · **[Questions](#questions)** · **[What you need](#what-you-need)** · **[Installing](#installing)** ·
**[Using it](#using-it)** · **[Technical docs](#technical-docs)**

## What works

As of 29 December 2026, tested on one phone.

| | Feature | Good to know |
| --- | --- | --- |
| ✅ | Home Screen, Settings, touch | Multi-touch works. Some screens stutter |
| ✅ | Graphics | Uses the phone's real GPU |
| ✅ | Wi-Fi | Rejoins networks it knows. Home networks only: no work or school logins (802.1X) |
| ✅ | Sound | Plays through the speakers. The volume is capped to protect them |
| ⚠️ | Bluetooth | AirPods play, with volume, noise cancellation and transparency. Opening the case nearby doesn't bring up the pairing card |
| ✅ | Alert slider | Top rings, middle vibrates, bottom is silent |
| ✅ | Flashlight | From Control Center, with adjustable brightness |
| ✅ | Brightness, volume buttons, keyboard | |
| ✅ | Battery and charging | Charging takes a moment to show up |
| ✅ | USB to a Mac | The Mac sees an iPhone |
| ✅ | Lock Screen customization | |
| ⚠️ | Apps | You can install app files (IPAs) from a Mac. Apps downloaded from the App Store don't run |
| ⚠️ | Vibration | Works for the alert slider, iOS itself, and ringtone and long vibrations in apps. Short taps in apps don't yet |
| ✅ | Power button | Hold it for a split second |
| ⚠️ | Shutting down | Used to crash at the very end, after saving. The fix is untested |
| ✅ | Video | Full screen too. Copy-protected video stays blank |
| ✅ | Files app | |
| ❌ | Calls, texts, mobile data | No driver for the modem yet |
| ❌ | Camera | |
| ❌ | AirDrop | |

The full list, with causes and progress, is in [Known issues](docs/known-issues.md).

## Questions

**Is there a ready-made download?**
No. It has to be built on a Mac, using iOS downloaded from Apple. Expect to spend time in a terminal.

**Does installing it remove Android?**
It erases what's stored in Android, not Android itself. The installer takes 32 GB from Android's storage for iOS, so Android has to be
reset once. After that you have both.

**Does iOS replace Android when the phone starts?**
No. You start iOS from a computer over USB each time. A normal restart brings back what the phone ran before.

**Will it work on another phone?**
Not this version. It is made for the OnePlus 11 5G, model **CPH2451**, with 16 GB of memory. Other OnePlus 11 models can have a different
screen, and flashing it on another phone can damage its data. See [UniXNU](https://github.com/UniXNU/UniXNU) for other devices.

**Is it usable as a main phone?**
No. Without calls, and with iOS's security off, it's for tinkering.

## What you need

- **A OnePlus 11 5G (CPH2451, 16 GB)** with an unlocked bootloader, and a custom Android ROM whose recovery allows root ADB.
  [crDroid](https://crdroid.net) does.
- **A Mac** with Xcode 27.
- **Plenty of disk space.** The iOS download is 12 GB, and unpacking and packing it takes about 33 GB more, before the build itself.
- **A USB cable**, and some comfort with the terminal, `adb` and `fastboot`.

## Installing

The [install guide](docs/install.md) has every command. In short:

1. Get the source code and the iOS download onto your Mac.
2. Build the boot image that starts iOS.
3. Copy two files from your phone: its graphics firmware and its speaker settings.
4. Make a 32 GB space for iOS on the phone. **This is the step that erases Android's data.**
5. Build iOS, write it to the phone and start it.

> [!WARNING]
> The build tools may print a `fastboot flash userdata` command. **Never run it.** On this phone that overwrites Android.

## Using it

**Start iOS.** Put the phone in fastboot mode, connect it to the Mac, and run this from the `UniXNU-salami` folder:

```sh
fastboot boot ../ios.img
```

If you made the [12 GB boot image](docs/install.md#more-memory-optional), use `../ios-12g.img` instead.

**Go back to Android.** Restart the phone.

**Pick another entry in the boot menu** if something misbehaves. It appears for five seconds while starting:

| Entry | Use it when |
| --- | --- |
| iOS | Always, unless you need one of the others |
| iOS (8GB), iOS (12GB) | iOS doesn't start, or misbehaves, with the most memory |
| iOS (12GB) - old speed | It got slower or less stable after an update |
| iOS (12GB) - NativeMetal graphics (test) | You want to test a new graphics driver. The screen may stay black |
| iOS (12GB) - old touch | Scrolling or taps got worse after an update |
| iOS (12GB) - hardware touch bus (test) | You want to test another way of reading the touchscreen |
| iOS (12GB) - no picture scaling (test) | You want to compare speed. Everything is laid out differently |
| iOS (12GB) - record performance | You are [measuring speed](docs/development.md#logs). It is slower than normal |
| iOS - no Bluetooth audio | iOS is slow, or the keyboard is missing |
| iOS - no app vibration | The Home Screen keeps restarting, or sound got worse |
| iOS + all Apple services (test) | You want to see if something missing, such as the AirPods card, appears. It may be slow |
| iOS - old video and sound path | Pictures or sound got worse after an update |
| iOS - no iPhone sound | Sound causes trouble |
| iOS - without the new features | Nothing else starts |

## Technical docs

- [Install guide](docs/install.md): every step and command
- [Known issues](docs/known-issues.md): what is broken, why, and what has been tried
- [Development notes](docs/development.md): hardware, boot switches, build details and logs
- [App Store research](docs/appstore-port.md)
- [UniXNU documentation](https://unixnu.com): how the project underneath works

Bug reports and pull requests are welcome. For a bug, say what you did, what you saw, and attach the
[log](docs/development.md#logs). Check it for personal details first.

## Credits

This is a port of [UniXNU-aston](https://github.com/MoyuZJ912/UniXNU-aston) by MoyuZJ912 (OnePlus Ace 3), which comes from
[UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) and [UniXNU](https://github.com/UniXNU/UniXNU) by the UniXNU contributors. They
did the hard part.

Thanks also to:

- [Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium), and Degdag and Robotix for its OnePlus 11 support
- The UniXNU ports for other phones (fuxi, asteroids, OnePlus 13T, pong) and rootstockos, for the sound, vibration, flashlight, icon and
  keyboard work
- hangkiki's hackios-xnu-kernel (OnePlus 9RT) and [degdag/tcmkbd](https://github.com/degdag/tcmkbd), for touch
- OnePlus, for its published kernel source, and Apple, for [XNU's](https://github.com/apple-oss-distributions/xnu)

[Development notes](docs/development.md#sources-and-licenses) say exactly what came from where.

## License

BSD-2-Clause-Patent, see [LICENSE](LICENSE). Files and patches from other projects keep their own license, named at the top of each. The AppSync add-ons in
`unixnu-patches` are GPL-3.0-or-later.

Apple, iOS and iPhone are trademarks of Apple Inc. OnePlus is a trademark of OnePlus. This project isn't affiliated with either.
