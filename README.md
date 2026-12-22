# What phones give away

An M5Stack CoreS3 that listens to the Bluetooth adverts of nearby phones and earbuds and shows what they say about themselves: how many iPhones, Android phones, earbuds and trackers are around, and what they're doing, such as a screen being on, someone on a call, or a phone asking for a Wi-Fi password. It only listens, so it never sends anything.

![The Nearby screen](docs/nearby.png)

*The Nearby screen: 15 devices heard in the last 30 seconds.*

## What it shows

Phones and earbuds send short Bluetooth adverts several times a second, so other devices can find them. Some say a lot more than "I'm here".

**Apple devices** send Continuity messages. Apple doesn't publish their layout; the app reads them using the [furiousMAC continuity research](https://github.com/furiousMAC/continuity):

- **Nearby Info**, from iPhones, iPads and Macs: what the user is doing, such as screen on, idle, audio playing while locked, driving or on a call.
- **Proximity Pairing**, from AirPods and Beats: the model, the left, right and case batteries, and a counter that goes up each time the case lid opens.
- **Instant Hotspot**, from iPhones with mobile data: battery, network type and signal bars.
- **Nearby Action**: what a device is asking for, such as a Wi-Fi password or setting up a new iPhone.
- **Find My**: a tracker or device that is away from its owner sends a long advert; one whose owner's phone is close by sends a short one.
- **AirPlay**: speakers and TVs.

**Android phones and earbuds** use Google's documented [Fast Pair](https://developers.google.com/nearby/fast-pair/specifications/service/provider) adverts: earbuds in pairing mode send their model number, and earbuds already paired to a Google account send account data. Google, Samsung and Microsoft Phone Link services in the adverts show what kind of phone it is.

## Using it

There are two summary screens, chosen with the buttons along the bottom:

- **Nearby** counts devices heard in the last 30 seconds, by kind: iPhones, iPads and Macs, Apple Watches, AirPods and Beats, AirPlay speakers and TVs, Android and Samsung, Android earbuds, and Find My tags.
- **Right now** counts what they're doing: screens on, audio playing while locked, driving, on a call, offering a hotspot, asking for Wi-Fi, AirPods lids opened, and earbuds pairing.

Tap a row for the devices it counts, or below the rows for all of them. Drag to scroll the list, tap a device for everything it says, and tap the top bar to go back.

## Privacy

- **It only listens.** The scan is passive, so the board never sends a request to any device.
- **No addresses are kept.** Each device's Bluetooth address is turned into a number with a random value picked at start-up, so the same phone gets a different number after a restart.
- **Nothing is saved.** Devices are kept in memory for 30 seconds after they were last heard, and nothing goes to the SD card.
- **No personal hashes.** Some Apple messages carry short hashes of the owner's phone number, email and Apple ID. The app never shows or prints them, including in its raw output.

## Run it

Install [PlatformIO](https://platformio.org), plug in the CoreS3, and from `firmware/`:

```bash
pio run -t upload
```

It works on the CoreS3 and CoreS3 SE.

Over serial (`pio device monitor`, 115200 baud):

- `list` prints the counts and every device with its signal strength and what it says.
- `raw` turns printing of each message's bytes on or off, without the hashes, to check the decoding.
- `shot` sends the screen; `tools/screenshot.py /dev/cu.usbmodem1101 out.png` saves it as a PNG.

## Licence

MIT ([LICENSE](LICENSE)).
