# ESP32-Based Autonomous Firefighting Robot

An academic robotics prototype combining ESP32 firmware, Wi-Fi-based remote control, environmental sensor monitoring, a servo-controlled water nozzle, and a trained fire-detection model checkpoint.

![Firefighting robot prototype](images/robot-1.jpg)

## Features

- Browser-based manual control of robot movement, nozzle orientation and water pump.
- Manual and externally commanded autonomous control modes.
- Real-time flame, gas, temperature, humidity and water-level monitoring.
- PWM motor control and pan/tilt servo positioning.
- HTTP endpoints for integration with an external computer-vision controller.
- Trained fire-detection model checkpoint (PyTorch format).

## System architecture

```mermaid
flowchart TD
    A[Flame, gas, temperature and water-level sensors] --> B[ESP32]
    C[Browser dashboard] <-->|Wi-Fi HTTP| B
    D[External vision controller] -.->|Control commands| B
    B --> E[Motor drivers and DC motors]
    B --> F[Pan and tilt servos]
    B --> G[Relay and water pump]
```

The firmware provides interfaces for an external vision controller. The trained checkpoint is included, but the original Python inference and cloud deployment code are not present in the supplied archive.

## Hardware

- ESP32 (verify exact board and GPIO compatibility with the chosen sketch)
- DC motors and motor drivers
- Pan/tilt servo motors
- Relay-controlled water pump and tank
- Two flame sensors
- MQ-2 gas sensor
- DHT11 or DHT22 (depending on firmware)
- Ultrasonic water-level sensor

## Web dashboard

![Robot monitoring and control interface](images/dashboard.png)

## Firmware variants

| Sketch | Purpose |
|---|---|
| robot_manual | Browser-based manual robot control and sensor dashboard |
| esp32_robot_mg90s | Manual firmware with angular MG90S servo control |
| manual_auto | Manual dashboard and external autonomous movement commands |
| nozzle_autonomous | HTTP control, absolute nozzle positioning and manual/auto modes |
| fire_robot_eap | Enterprise Wi-Fi firmware variant |

## Setup

1. Install Arduino IDE, an ESP32 Arduino board package compatible with the pin-based LEDC API (3.x), ESP32Servo and DHT sensor libraries. The enterprise Wi-Fi variant may require additional compatibility checks.
2. Open **one** sketch from the firmware directory; these are alternatives, not files to compile together.
3. Verify all pin assignments, servo ranges, sensor variants and motor/pump polarity against the physical wiring before connecting power.
4. Replace Wi-Fi placeholders locally. Do not commit real credentials.
5. Select the matching ESP32 board and serial port, then compile and upload.
6. Read the device IP from the serial monitor. For sketches with a root dashboard, visit the device IP on a trusted isolated local network.

### Example HTTP interface

Routes differ between variants; inspect the selected sketch before integration.

| Endpoint | Function |
|---|---|
| /data | Sensor telemetry |
| /ping | Health check (nozzle/EAP variants) |
| /forward, /backward, /left, /right, /stop | Drive commands |
| /relay_on, /relay_off | Pump control |
| /mode?type=manual or auto | Mode selection (nozzle/EAP variants) |
| /set?pan=90&tilt=90 | Absolute nozzle angles (nozzle/EAP variants) |

## Model

The original trained checkpoint is stored at `models/best.pt`. Model architecture, training dataset, class mapping and evaluation metrics are not independently verified in the supplied files. Use only trusted checkpoints and compatible inference software.

## Limitations and safety

This is an educational prototype, not a certified fire suppression system. The HTTP interfaces do not implement authentication; never expose them to the public internet. Test actuation with the pump disconnected and wheels lifted or restrained. Do not use the prototype on live, electrical, chemical or fuel fires. Autonomous detection-to-actuation and deployment performance have not been independently reproduced.

## Contributors

Department of Electronics and Communication Engineering, Amrita Vishwa Vidyapeetham.

- Prajesh K
- A. M. Kaushik Reddy
- P. V. Praneeth

## Future work

- Reproducible vision inference and integration pipeline.
- Authenticated control and emergency-stop interlocks.
- Quantitative detection and response-time evaluation.
- Improved autonomous navigation and obstacle avoidance.
