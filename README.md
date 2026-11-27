
# ONETRONIX ESP-SR Voice RGB

Offline voice-controlled RGB LED using ESP-SR.

## Hardware

- ESP32-S3 N16R8
- INMP441 I2S microphone
- WS2812-compatible addressable RGB LED
- 16 MB Flash
- 8 MB Octal PSRAM

## Software

- ESP-IDF 6.1
- C++
- ESP-SR 2.6.2
- LED Strip 3.1.1

## Features

- Offline wake-word recognition
- WakeNet 9
- MultiNet 6 English
- Custom colour commands
- WS2812 RGB control
- Automatic return to wake-word mode
- No internet connection required

## Voice Commands

| Voice command | LED action |
|---|---|
| Hi ESP | Activate command recognition |
| Red | Red |
| Green | Green |
| Blue | Blue |
| Yellow | Yellow |
| Purple | Purple |
| White | White |
| Orange | Orange |
| Off | LED off |

After every recognized command, the ESP32 immediately returns to
waiting for the wake word.

If no command is recognized within 6 seconds, it also returns
to wake-word mode.

## Hardware Connections

### INMP441

| Microphone pin | ESP32-S3 |
|---|---|
| VDD | 3.3V |
| GND | GND |
| L/R | GND |
| SCK | GPIO38 |
| WS | GPIO39 |
| SD | GPIO40 |

IMPORTANT: Verify the GPIO assignments against your actual wiring.

### RGB LED

| LED connection | ESP32-S3 |
|---|---|
| Data | GPIO48 |

The firmware assumes a WS2812-compatible GRB pixel.

## ESP-SR Installation

ESP-SR is installed through the ESP-IDF Component Manager.

### Step 1: Install project dependencies

Open the ESP-IDF terminal in the project directory.

Run:

    idf.py set-target esp32s3

Then:

    idf.py reconfigure

The Component Manager will download the declared dependencies.

### Step 2: Configure speech models

Run:

    idf.py menuconfig

Open:

    ESP Speech Recognition

Select the following:

1. Model data path:
   Read model data from flash.

2. WakeNet model:
   Hi ESP (wn9_hiesp).

3. English Speech Commands Model:
   General English recognition (mn6_en).

The supplied sdkconfig.defaults already requests these
model selections.

Save and exit menuconfig.

### Step 3: Configure microphone pins

Open:

    main/main.cpp

Check these definitions:

    #define MIC_BCLK_GPIO 38
    #define MIC_WS_GPIO 39
    #define MIC_DOUT_GPIO 40

Change them to match your wiring.

### Step 4: Build firmware

Run:

    idf.py build

### Step 5: Flash firmware and speech models

Connect your ESP32-S3.

Run:

    idf.py flash

ESP-SR's build integration automatically generates the
selected model image and flashes it to the partition
named "model".

### Step 6: Open serial monitor

Run:

    idf.py monitor

The serial monitor should report:

    ONETRONIX ESP-SR VOICE RGB
    WakeNet model: wn9_hiesp
    MultiNet model: mn6_en
    SYSTEM READY
    Say: HI ESP

## Expected Operation

1. Say "Hi ESP".
2. Wait for wake-word detection.
3. Say a colour command.
4. The RGB LED changes colour.
5. The ESP32 returns to waiting for "Hi ESP".

## Important Notes

- Speech recognition runs locally on the ESP32-S3.
- Wi-Fi and internet are not required.
- Speech models are downloaded through ESP-SR dependencies
  and flashed separately from the application firmware.
- GPIO settings can be edited in main.cpp.
- The microphone sample conversion may need adjustment
  depending on the actual microphone signal level.

## Project Structure

    ESP-SR-Voice-RGB/
    |
    |-- main/
    |   |-- main.cpp
    |   |-- CMakeLists.txt
    |   |-- idf_component.yml
    |
    |-- CMakeLists.txt
    |-- partitions.csv
    |-- sdkconfig.defaults
    |-- README.md

---

ONETRONIX INDIA PVT. LTD.
ESP32-S3 | ESP-IDF | ESP-SR

