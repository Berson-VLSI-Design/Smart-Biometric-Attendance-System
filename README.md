# 🛡️ Smart Biometric Attendance System (IoT Edge + Cloud SOC)

An enterprise-grade, distributed IoT biometric attendance system. This project bridges low-latency embedded C electronics (ESP32-S3) with a high-level Python/SQLite relational cloud backend, featuring a real-time Security Operations Center (SOC) built in Streamlit.

## 🚀 Key Features

* **Dual-Core Asymmetric Multiprocessing (AMP):** Utilizes FreeRTOS to pin real-time biometric UART polling to Core 1, and asynchronous MQTT Wi-Fi telemetry to Core 0, achieving sub-second UI response times.
* **Remote Two-Way Hardware Enrollment:** Administrators can dynamically force the physical hardware node into "Enrollment Mode" via an MQTT RPC command directly from the web dashboard.
* **Relational Student Information System (SIS):** Moves beyond flat CSV logging by utilizing a 5-table SQLite relational database to handle complex multi-class course rosters and student identity mapping.
* **Single-Scan Biometric Hack:** Implements custom buffer-cloning logic to bypass the standard R307 2-scan requirement, preventing `0x0A` matching errors and speeding up user registration.
* **Isolated Power Plane:** Custom hardware design utilizing a TP4056 charge controller and MT3608 boost converter to isolate the 5V biometric sensor from the ESP32's 3.3V logic, preventing brownout crashes during Wi-Fi transmission.

## 🧰 Technology Stack

**Embedded Edge Node:**
* **MCU:** ESP32-S3-DevKitC-1
* **Sensors/UI:** R307S Optical Fingerprint Scanner, 0.96" SSD1306 OLED (I2C)
* **Framework:** ESP-IDF v5.x (C/C++), FreeRTOS

**Cloud & Backend:**
* **Protocol:** MQTT v3.1.1 (HiveMQ)
* **Daemon:** Python 3.10 (paho-mqtt)
* **Database:** SQLite3
* **Dashboard:** Streamlit

## 📂 Repository Structure

```text
├── main/                       # ESP32 Embedded C Firmware
│   ├── CMakeLists.txt
│   └── secure_biometric_node.c # Core RTOS logic, MQTT, and Sensor Drivers
├── cloud_dashboard/            # The Software Backend (Python)
│   ├── init_db.py              # SQLite Schema initialization script
│   ├── mqtt_listener.py        # Headless background telemetry daemon
│   ├── dashboard.py            # Streamlit interactive web application
│   └── run.sh                  # Bash bootloader script
├── CMakeLists.txt              # Root CMake configuration
├── .gitignore                  
└── README.md

# Configure your Wi-Fi Hotspot credentials
idf.py menuconfig 

# Build and flash to the ESP32-S3
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor

cd cloud_dashboard
python3 -m venv venv
source venv/bin/activate
pip install paho-mqtt streamlit pandas

python init_db.py

./run.sh