# ESP32 Node — Phase B: Firmware with ESP-IDF

Field node of the secure IoT system: an ESP32 running FreeRTOS that will publish its measurements to the gateway over mutually authenticated TLS.

> **Step 1** — Set up the toolchain, understand the anatomy of an ESP-IDF project, build and flash a first firmware, and observe the ESP32 boot chain.

---

## Environment

| Item | Value |
|---|---|
| Framework | ESP-IDF v6.0.2 |
| Target | `esp32` — Xtensa toolchain `xtensa-esp-elf` (bare metal: no OS underneath, FreeRTOS is linked into the firmware) |
| Flashing tool | esptool v5.6.0 |
| Chip | **ESP32-D0WD, revision v1.0**, dual core 240 MHz, Wi-Fi + BT |
| USB-serial bridge | CH340 (`/dev/ttyUSB0`, `ch341` driver) |
| Host | Debian VM (VirtualBox, USB passthrough); user added to the `dialout` group to access the serial port without root (least privilege) |

---

## Hardware assessment

Checking the chip revision came first, because it decides which security features are available:

- **Secure Boot v2 requires revision v3.0 or later.** This chip (v1.0) only supports the older Secure Boot v1.
- Early ESP32 revisions are known to be **vulnerable to fault injection** (voltage glitching), which can bypass secure boot and flash encryption. This was addressed in revision v3.0.

| Board | Role |
|---|---|
| ESP32 rev v1.0 (this board) | All of Phase B except secure boot; then the **vulnerable reference target** for Phase C |
| ESP32-C3 or S3 (to come) | Secure Boot v2 and flash encryption |

---

## Reproduce

```bash
. ~/esp/esp-idf/export.sh
cd 01-hello
idf.py set-target esp32
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor    # exit: Ctrl+T then Ctrl+X
```

`01-hello` starts from Espressif's `hello_world` example. My configuration choices are kept in `sdkconfig.defaults`.

---

## From source to flash

**Minimal project:** a root `CMakeLists.txt` (the project), a `main/CMakeLists.txt` (the `main` component) and a C file defining `app_main()`. Everything in ESP-IDF is a component; this hello world already pulls in 51 of them. `app_main()` is not the real entry point: it runs as a FreeRTOS task once the system is up.

**Build outputs and flash layout:**

| Address | Content | Size |
|---|---|---|
| `0x1000` | Second-stage bootloader | 26 KB |
| `0x8000` | Partition table | 3 KB |
| `0x10000` | Application (`factory` partition, 1 MB) | 121 KB |

The `.elf` file (2.4 MB, with symbols) stays on the host for debugging; only the raw `.bin` image is written to flash.

**Memory usage:** 43 KB of code executed from flash, 42 KB of IRAM out of 128 KB, 12.6 KB of DRAM out of 180 KB. For comparison, the Linux gateway uses 11 MB of RAM.

**Boot chain observed in the serial monitor:**

```
ROM (fixed in silicon) → bootloader at 0x1000 → partition table at 0x8000
  → application at 0x10000 → ESP-IDF startup (CPU, heap, FreeRTOS) → app_main()
```

Same principle as the Linux gateway (ROM → bootloader → system → first program), at a much smaller scale.

---

## Security findings

| # | Finding | Planned fix |
|---|---|---|
| 1 | The app image carries a SHA-256 hash checked by the bootloader: this guarantees **integrity, not authenticity** — anyone can compute it for their own firmware | Signed images (Secure Boot v2) on the second board; signed OTA updates |
| 2 | The flash is an **external chip**, readable over USB or after desoldering: code and any stored secret are in plaintext | Flash encryption (key kept in eFuses) |
| 3 | Debug logs are sent **in plaintext over UART** | Lower log level for production; never log secrets |
| 4 | Security options live in `sdkconfig` and burn eFuses **irreversibly** | Always verify them in `sdkconfig` (`grep`), never only in the menuconfig UI |
| 5 | Single application partition: no update path | Two OTA partitions (4 MB flash: ~1.9 MB each) |

*References: [ESP-IDF Programming Guide (v6.0)](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/)*

---

## Step 2 — FreeRTOS: priorities and queues

### `02-tasks`: priorities and starvation

Two tasks pinned to core 0. `rapide` (priority 6) first used a **busy wait** (`esp_rom_delay_us`), which never gives the CPU back:

```
I (14788) prio: Rapide : tour 29
E (15258) task_wdt: Task watchdog got triggered. The following tasks/users did not reset the watchdog in time:
E (15258) task_wdt:  - IDLE0 (CPU 0)
E (15258) task_wdt: CPU 0: rapide
E (15258) task_wdt: CPU 1: IDLE1
```

`lente` was never even created: `app_main` (priority 1, core 0) stayed preempted by `rapide`. The task watchdog detected that the idle task of core 0 could not run.

With a **blocking delay** (`vTaskDelay`), both tasks run: each one sleeps on its own timer, and priority only matters when several tasks are ready at the same time.

```
I (258) prio: Rapide : tour 0
I (258) prio: Lente : tour 0
I (268) main_task: Returned from app_main()
I (2258) prio: Rapide : tour 4
I (2268) prio: Lente : tour 1
```

**Takeaway:** a high-priority task must block regularly, otherwise it starves every lower-priority task on its core, including `app_main`.

### `03-queue`: producer / consumer

A `capteur` task produces one measurement per second; an `envoi` task consumes one every 2.5 s (simulated slow network). They communicate through a 5-slot queue that **copies** each measurement.

```
I (7768) queue: Envoi : mesure 3 envoyée (29.3 °C), 4 en attente
I (8268) queue: Capteur : mesure 8 déposée (26.7 °C)
W (9368) queue: Capteur : file pleine, mesure 9 PERDUE
I (10268) queue: Envoi : mesure 4 envoyée (29.3 °C), 4 en attente
```

**Takeaway:** when the producer is faster than the consumer, the queue fills up and data is lost. Queue size and task rates must be designed together — a real question for the node when Wi-Fi drops: how many measurements should be kept until it comes back?

### `04-mutex`: race condition and mutual exclusion

Two tasks, one pinned to each core, increment a shared counter 100,000 times each. `compteur++` is not atomic: it is a read, an add and a write, so the two cores can overwrite each other's updates. `UTILISER_MUTEX` switches the protection on or off at compile time.

```
I (3258) mutex: Attendu : 200000, obtenu : 106442 (mutex désactivé)
I (3658) mutex: Attendu : 200000, obtenu : 200000 (mutex activé)
```

- **Without a mutex**, almost half of the increments are lost. The result was identical across resets: with nothing else running, the timing of both cores is perfectly reproducible. In a real system (Wi-Fi, interrupts, other tasks), it would change from run to run — the bug is there either way.
- **With a mutex** around `compteur++`, the result is exact, but the work takes **over 3 seconds** instead of a few milliseconds: taking and giving the lock, and waiting for the other core, has a cost.

**Takeaways:**
- Protect shared resources with a mutex, and keep critical sections as short as possible.
- Waiting "long enough" (`vTaskDelay(3000)` in `app_main`) is not synchronization: here the main task only printed a correct result because it could not run before the core-0 task finished. Completion should be signaled explicitly (semaphore or task notification).
- The best design avoids sharing altogether: on the node, the sensor and network tasks will communicate through a queue.
## Step 3 — Publishing to the gateway over mutual TLS

`05-mqtt-mtls/` is based on ESP-IDF's `ssl_mutual_auth` example (taken from the component registry since ESP-IDF v6).

- The node authenticates with its own certificate (`CN=node1`), signed by the project CA. It verifies the broker's certificate against the same CA and requires the name `gateway`, since it connects by IP address.
- It publishes a test value every 5 s to `sensors/node1/temperature` with QoS 1: each message is acknowledged by the broker, which also enforces the ACL (`node1` may only write to its own topics).
- Certificates and key are embedded in the firmware at build time. They are not in the repository: copy them from the PKI generated by `gateway/tools/gen-pki.sh`.

```bash
cp ~/embarque/pki/node1.crt main/client.crt
cp ~/embarque/pki/node1.key main/client.key
cp ~/embarque/pki/ca.crt    main/ca.crt
idf.py menuconfig      # Example Connection Configuration: Wi-Fi SSID and password
idf.py build flash monitor
```

```
I (8238) mqtts_example: MQTT_EVENT_CONNECTED
I (8248) mqtts_example: published 20, msg_id=1844
I (8278) mqtts_example: MQTT_EVENT_PUBLISHED, msg_id=1844
```

**Known limits**

- The private key sits in plain flash: this ESP32 (rev 1.0) cannot reliably encrypt it. Anyone holding the board can extract it and impersonate `node1`, within the limits of its ACL. This is a target for the attack phase.
- The published value is a test value until the DHT11 driver is written.
- The home router's mixed WPA2/WPA3 mode was refused (Wi-Fi reason 17); the node connects through a WPA2-only network.
## Step 4: Real sensors and local display

The test value is replaced by real measurements. The node reads a DHT11 (temperature, humidity) and a photoresistor (light), shows them on a 16x2 LCD and publishes them over mutual TLS when the gateway is reachable.

### Wiring

| Part | Pin | ESP32 |
|---|---|---|
| DHT11 module (KY-015) | S / middle / - | GPIO 4 / 3V3 / GND |
| LCD 16x2 + PCF8574 I2C backpack | SDA / SCL / VCC / GND | GPIO 21 / GPIO 22 / 3V3 / GND |
| Photoresistor + 10 kΩ divider | 3V3 → LDR → GPIO 34 → 10 kΩ → GND | ADC1 channel 6 |

The light sensor is on ADC1 on purpose: ADC2 cannot be used while Wi-Fi is running.

<p align="center">
  <img src="docs/img/node1-hardware.jpg" alt="node1 on the breadboard: ESP32, DHT11, photoresistor divider and 16x2 LCD showing MQTT:ok" width="480">
</p>

### DHT11 driver, written from the datasheet

`components/dht11/` implements the single-wire protocol without any third-party library:

- start signal: host pulls the line low for at least 18 ms, then releases it
- sensor response: 80 µs low, 80 µs high
- 40 bits: each bit is 50 µs low followed by 26-28 µs high (`0`) or 70 µs high (`1`); the driver classifies bits with a 40 µs threshold, which leaves a margin on both sides
- interrupts are disabled during the 4 ms frame (FreeRTOS critical section), so a Wi-Fi interrupt cannot stretch a measured pulse
- every wait has a timeout: an unplugged sensor returns `ESP_ERR_TIMEOUT` instead of blocking
- data is never trusted blindly: checksum check (`ESP_ERR_INVALID_CRC`) and range check (`ESP_ERR_INVALID_RESPONSE`)
- reads closer than 1 s apart are refused (`ESP_ERR_INVALID_STATE`), as required by the datasheet

The frame decoder (`dht11_frame.c`) has no hardware dependency, so it is unit-tested on the host:

```
$ gcc -Wall -Wextra -I components/dht11/include components/dht11/dht11_frame.c \
      components/dht11/test_host/test_dht11_frame.c -o /tmp/test_dht11 && /tmp/test_dht11
All DHT11 frame tests passed
```

Tested on hardware in two steps. Sensor unplugged, the error path works and nothing is published:

```
W (293) mqtts_example: DHT11 read failed: ESP_ERR_TIMEOUT
W (2313) mqtts_example: DHT11 read failed: ESP_ERR_TIMEOUT
```

Sensor plugged in:

```
I (4334) mqtts_example: T=15 C  H=86 %
I (6354) mqtts_example: T=15 C  H=86 %
```

### LCD and light sensor

- `components/lcd1602/`: HD44780 driver in 4-bit mode through the PCF8574 I/O expander, following the datasheet init sequence. Lines are written with a fixed length of 16 characters, so a long string can never overflow the display memory.
- `components/light_sensor/`: averages 8 ADC samples and returns a relative brightness from 0 to 100 %. It is not calibrated in lux.

### Local first, network second

Sensors and display run in their own FreeRTOS task, started before the Wi-Fi connection. The node keeps measuring and displaying even when the network is down, and only valid readings are published, only while the MQTT session is up:

```
I (878) example_connect: Connecting to Wilfried...
I (1718) node1: T=17 C  H=84 %
I (1748) node1: L=11 %
I (3298) example_connect: Wi-Fi disconnected 201, trying to reconnect...
I (6788) node1: T=17 C  H=83 %
```

Topics, all covered by the existing ACL (`topic write sensors/node1/#`):

| Topic | Payload |
|---|---|
| `sensors/node1/temperature` | °C, integer |
| `sensors/node1/humidity` | %, integer |
| `sensors/node1/light` | relative %, integer |

End-to-end check: the node joins the home Wi-Fi with WPA3, connects to the gateway over mutual TLS, and the read-only `monitor` client receives the three topics every 5 s:

```
$ mosquitto_sub -h 127.0.0.1 -p 8883 --cafile ca.crt --cert monitor.crt --key monitor.key -t 'sensors/#' -v
sensors/node1/temperature 12
sensors/node1/humidity 85
sensors/node1/light 13
```

### Wi-Fi note: Wi-Fi 7 router and the ESP32

The home router is a Wi-Fi 7 Freebox. In its default "WPA2/3 compatibility" mode, the ESP32 failed with reason 17 (`IE_IN_4WAY_DIFFERS`): the security information announced during the 4-way handshake did not match the beacon. Switching only the 2.4 GHz band to the standard "WPA2/3 transition" mode fixed it, and the node now joins with WPA3 and protected management frames:

```
wifi:security: WPA3-SAE-EXT H2E, phy: bgn, rssi: -58, cipher(pairwise:0x3, group:0x3), pmf:1
```
---

## Next steps

- [x] FreeRTOS tasks and queues
- [x] Mutex (shared resource protection)
- [x] Peripheral driver for a real sensor, written from its datasheet
- [x] MQTT automatic reconnection after a gateway outage
- [x] MQTT, then mutual TLS with a private PKI
- [ ] Signed OTA updates

---

