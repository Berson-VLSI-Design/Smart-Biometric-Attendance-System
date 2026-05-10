#!/bin/bash

echo "🚀 Booting Smart Biometric Attendance System..."

# 1. Activate the Python virtual environment
source venv/bin/activate

# 2. Set up a trap to cleanly shut down the background daemon when you press Ctrl+C
trap 'echo -e "\n🛑 Shutting down system..."; kill $(jobs -p); exit' SIGINT SIGTERM

# 3. Start the MQTT Telemetry Daemon in the background (notice the &)
echo "📡 Starting MQTT Telemetry Daemon..."
python mqtt_listener.py &

# 4. Start the Streamlit SOC Dashboard in the foreground
echo "📊 Starting Streamlit Dashboard..."
streamlit run dashboard.py