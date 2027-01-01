# WiFi Push Button with ESP32

Firmware for a battery-powered push button based on a Seeed Studio XIAO ESP32-C6. The board sleeps until the button is pressed, connects to WiFi, sends one MQTT message and goes back to sleep. The message tells the backend: "button pressed".

```text
 button        +--------------------------+   WiFi / MQTT   +--------+      +---------+
 GPIO 0 HIGH ->| wake up, connect, send,  | --------------> | broker | ---> | backend |
               | sleep                    |                 +--------+      +---------+
               +--------------------------+
```

## Behaviour

1. The button pulls GPIO 0 HIGH and wakes the board.
2. The board connects to the saved WiFi and to the MQTT broker.
3. It gets the time from the NTP server and publishes one status message.
4. It switches WiFi off and sleeps until the next press.

A power-on or reset also sends one message. The backend tells the two apart by the `WakeUp` field, see [MQTT message](#mqtt-message).

### When sending fails

| Step | Limit |
|---|---|
| WiFi | 2 attempts of up to 10 s each |
| MQTT | 3 attempts; only 1 if the broker refuses the login |
| NTP | 2 requests of about 1 s each; without an answer the message is sent with an empty timestamp |

If the message cannot be sent, the board sleeps for 60 s, wakes up by timer and tries again. After 5 retries, which takes about 5 to 7 minutes, it gives up and sleeps until the next press. The timer is only active while a message is waiting.

- A retried message keeps its original `WakeUp` value, but its timestamp is the time of sending, not of the press.
- Several presses during an outage result in one message. Each new press restarts the 5 retries.

### Sleep modes

`USE_DEEP_SLEEP` in `xiao.ino` selects the mode.

| | Deep sleep (`YES`, default) | Light sleep (`NO`) |
|---|---|---|
| Power consumption while asleep | lowest | higher |
| After waking up | board reboots, continues in `setup()` | program continues in `loop()` |
| Variables | lost, except those marked `RTC_DATA_ATTR` | kept |
| `WakeUp` after a button press | `EXT1` | `GPIO` |
| `bootCount` | counts every wakeup, including retries | counts only power-on and reset (stays 1) |
| `Uptime` | starts at 0 after every wakeup | keeps counting |

While GPIO 0 stays HIGH, the board wakes up again immediately and sends another message. This applies to both modes.

## Hardware

| GPIO | Function |
|---|---|
| 0 | button, active HIGH |

![Circuit diagram: button, pull-down resistor and battery on the XIAO ESP32-C6](docs/schaltplan.svg)

| Part | Value | Connection |
|---|---|---|
| U1 | Seeed Studio XIAO ESP32-C6 | |
| S1 | push button, normally open | between 3V3 and D0 (GPIO 0) |
| R1 | 10 kΩ | pull-down from D0 to GND |
| C1 | 100 nF, optional | from D0 to GND, suppresses interference on long button wires |
| BT1 | rechargeable 3.7 V Li-ion/LiPo battery, one cell, with protection circuit | solder pads on the back: BAT+ next to D5, BAT- next to D8 |

**Battery:** check the polarity with a multimeter before soldering; the battery is charged through the USB-C port. Do not connect non-rechargeable batteries to the BAT pads, because the board would try to charge them.

R1 is required. The firmware does not enable an internal pull-down, and an open input can wake the board at random.

## Installation

### 1. Board package and libraries

Install the **esp32** board package by Espressif in the Arduino IDE and select the board **XIAO_ESP32C6**. The sketch was last compiled with package version 3.3.12 and these libraries:

| Library | Version |
|---|---|
| WiFiManager (tzapu) | 2.0.17 |
| PubSubClient | 2.8 |
| ArduinoJson | 7.4.3 |
| NTPClient | 3.2.1 |
| Time | 1.6.1 |

### 2. Create credentials.h

`credentials.h` is not in the repository, but the sketch includes it. Create an empty file with this name in the sketch folder. WiFi and MQTT access data are not entered there but in the setup portal.

### 3. Upload and set up

1. Compile and upload the sketch. The serial monitor runs at 115200 baud.
2. Without a reachable saved WiFi, the board opens the access point `Wifi-Switch-Setup` (password: `ACCESS_POINT_PASS` in `MqttWifi.h`).
3. Connect to it and open <http://192.168.4.1> if the page does not appear by itself.
4. Enter the WiFi and MQTT data and save.

The portal closes after 50 s without activity. Press reset to open it again.

| Portal field | Meaning |
|---|---|
| Device name | used as MQTT client ID and as `cli` in the message; must be unique on the broker. Default: `E` plus six hex digits derived from the MAC address |
| MQTT Broker, MQTT Port | address of the broker; an invalid port is replaced by 1883 |
| MQTT User, MQTT Password | login, up to 31 characters each |
| MQTT Client ID | currently without effect, the device name is used |
| MQTT Topic root | prefix of the topic, without a trailing slash |

### Changing the settings later

To open the portal at any time:

1. Press and hold the button.
2. Press reset briefly and keep holding the button for about 2 more seconds.
3. Release the button. The access point `Wifi-Switch-Setup` appears.

To change only MQTT settings, leave the WiFi name and password empty: the portal saves, closes and the board connects to the saved WiFi. Without any input the portal closes after 50 s and the old settings stay.

The portal also opens by itself if the saved WiFi cannot be reached, but only after a power-on or reset, or after a button press if no WiFi has been saved yet.

## Configuration

| Setting | File | Default | Meaning |
|---|---|---|---|
| `USE_DEEP_SLEEP` | `xiao.ino` | `YES` | sleep mode |
| `TIME_TO_SLEEP` | `xiao.ino` | 60 | seconds until an unsent message is retried |
| `MAX_SEND_RETRIES` | `xiao.ino` | 5 | retries before giving up |
| `ntpServer` | `xiao.ino` | local server | time server |
| `timeZone` | `xiao.ino` | Germany | time zone with daylight saving rule |
| `WAKEUP_PIN` | `xiao.h` | GPIO 0 | button pin; light sleep uses a fixed GPIO 0 in `setup()`, change both |
| `PORTAL_BUTTON_HOLD_ms` | `xiao.h` | 1000 | how long the button must stay pressed after a reset to open the portal |
| `WIFI_CONNECT_TIMEOUT_s` | `MqttWifi.h` | 10 | longest wait per WiFi attempt |
| `WIFI_CONNECT_RETRIES` | `MqttWifi.h` | 2 | WiFi attempts per wakeup |
| `WIFI_PORTAL_TIMEOUT_s` | `MqttWifi.h` | 50 | how long the setup portal stays open |
| `MQTT_MAX_CONNECTION_ATTEMPTS` | `MqttWifi.h` | 3 | MQTT attempts per wakeup |
| `MQTT_RETRY_DELAY_ms` | `MqttWifi.h` | 500 | pause between MQTT attempts |
| `MQTT_SOCKET_TIMEOUT_s` | `MqttWifi.h` | 3 | longest wait for a broker reply |
| `MQTT_BUFFER_SIZE` | `MqttWifi.h` | 512 | largest MQTT packet in bytes, topic included |

## MQTT message

Topic: `<topic root>/telemetry`, QoS 0, **not retained**.

```json
{"cli":"E123456","timestamp":"2026-12-31 14:30:00.0","vers":"2027-01-01_V02","Uptime":2950,"MqttRecon":1,"Rssi":-66,"bootCount":12,"WakeUp":"EXT1"}
```

| Field | Meaning |
|---|---|
| `cli` | device name |
| `timestamp` | local time of sending, empty if the time server did not answer |
| `vers` | firmware version |
| `Uptime` | milliseconds since the last boot |
| `MqttRecon` | MQTT connection attempts since this wakeup |
| `Rssi` | WiFi signal in dBm |
| `bootCount` | number of boots since power-on or reset |
| `WakeUp` | reason for the message, see below |

| `WakeUp` | Meaning |
|---|---|
| `EXT1` | button pressed (deep sleep) |
| `GPIO` | button pressed (light sleep) |
| `UNDEFINED` | power-on or reset, **not a button press** |

Notes for the backend:

- Only treat messages with `EXT1` or `GPIO` as a button press.
- Add the time of arrival if `timestamp` is empty.
- The backend must be connected when the message arrives; the broker does not keep it.

Older firmware versions published retained messages. After updating, delete the old one once, otherwise the broker keeps delivering it:

```sh
mosquitto_pub -h <broker> -u <user> -P <password> -t "<topic root>/telemetry" -r -n
```

## Program flow

```text
power-on / reset / wakeup from deep sleep
  setup()
    buttonHeld()              after power-on or reset only: open the portal?
    connectNetwork()          remember the wakeup reason
      setUpWifiData()         load settings, connect WiFi, open portal if needed or requested
      initMQTT()
      reconnectMQTTClient()
  loop()
    SendStatusData()          get the time, publish the message
    handleSleepMode()         WiFi off, set the retry timer if needed, sleep
                              deep sleep: ends here, next wakeup starts in setup()
    connectNetwork()          light sleep only, then loop() starts again
```

| File | Content |
|---|---|
| `xiao.ino` | main program, message, time, sleep modes, retries |
| `xiao.h` | button pin |
| `MqttWifi.ino`, `MqttWifi.h` | settings, setup portal, WiFi and MQTT connection |
| `credentials.h` | not in the repository, may be empty |

WiFi access data is stored by the ESP32 WiFi driver, all other settings in the flash namespace `config`.

## Known limitations

- With QoS 0 the broker does not confirm a message. It can be lost if the connection breaks at the moment of sending.
- The MQTT connection does not use TLS.
- The device does not subscribe to any topic. `MqttCallback()`, `ConfigTopic` and the `Switch_*` topics are prepared but have no function.
- The battery voltage is not measured. The Seeed example uses A0 for this, which is the button pin here; use A1 or A2 instead.

## Troubleshooting

| Serial output or symptom | Cause |
|---|---|
| `WiFi not connected, starting config portal` | Saved WiFi not reachable or none saved; the portal is open for 50 s |
| `Button held during reset, starting config portal` | Portal opened on request |
| `MQTT connection failed, rc=...` | Broker unreachable or login refused. `rc=-2`: no network connection, `rc=-4`: no reply, `rc=5`: not authorised |
| `No NTP time available, using empty timestamp` | Time server did not answer |
| `Status not sent, retry 1 of 5 in 60 s` | Message waiting, next attempt by timer |
| `Status not sent, giving up until the next wakeup` | All retries failed, this message is lost |
| Board sends messages continuously | GPIO 0 stays HIGH: check the button and the pull-down resistor |
| Serial monitor disconnects | Normal while the board sleeps, if it is connected by USB |

## Xiao 

Webpage: https://wiki.seeedstudio.com/xiao_esp32c6_getting_started/
