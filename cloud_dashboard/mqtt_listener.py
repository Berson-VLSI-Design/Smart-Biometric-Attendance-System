import paho.mqtt.client as mqtt
import sqlite3
import json
import uuid

# --- CONFIGURATION ---
BROKER = "broker.hivemq.com"
PORT = 1883
TOPIC = "berson/ece/biometric/auth" 

def process_scan(payload_str):
    try:
        data = json.loads(payload_str)
        event_type = data.get("event")
        
        conn = sqlite3.connect("university_system.db")
        cursor = conn.cursor()

        # --- SCENARIO A: Normal Attendance Scan ---
        if event_type == "AUTH_ATTEMPT":
            finger_id = data.get("id") 
            cursor.execute("SELECT Student_ID, Name FROM Students WHERE Fingerprint_ID = ?", (finger_id,))
            student = cursor.fetchone()

            if student:
                student_id, student_name = student
                cursor.execute("SELECT Value FROM System_State WHERE Key = 'Active_Course'")
                active_course = cursor.fetchone()[0]

                cursor.execute("SELECT * FROM Enrollments WHERE Student_ID = ? AND Course_ID = ?", (student_id, active_course))
                if cursor.fetchone():
                    cursor.execute("INSERT INTO Attendance (Student_ID, Course_ID, Status) VALUES (?, ?, 'ACCESS GRANTED')", (student_id, active_course))
                    print(f"✅ ACCESS GRANTED: {student_name} marked Present for {active_course}")
                else:
                    cursor.execute("INSERT INTO Attendance (Student_ID, Course_ID, Status) VALUES (?, ?, 'DENIED - Not Enrolled')", (student_id, active_course))
                    print(f"🚨 ACCESS DENIED: {student_name} is NOT enrolled in {active_course}")
            else:
                print(f"🚨 ACCESS DENIED: Unregistered Hardware ID ({finger_id}).")

        # --- SCENARIO B: New User Enrollment Success ---
        elif event_type == "ENROLL_SUCCESS":
            new_finger_id = data.get("id")
            student_id = data.get("student_id")
            name = data.get("name")
            
            try:
                # Insert the newly mapped fingerprint into the database
                cursor.execute("INSERT INTO Students (Student_ID, Name, Fingerprint_ID) VALUES (?, ?, ?)", 
                               (student_id, name, new_finger_id))
                print(f"🎉 HARDWARE ENROLLMENT COMPLETE: {name} successfully mapped to Fingerprint ID #{new_finger_id}")
            except sqlite3.IntegrityError:
                print(f"⚠️ Error: Student ID {student_id} already exists in the database.")

        conn.commit()
        conn.close()

    except Exception as e:
        print(f"❌ System Error: {e}")

def on_connect(client, userdata, flags, rc):
    print(f"☁️ Connected to HiveMQ. Listening on: {TOPIC}")
    client.subscribe(TOPIC)

def on_message(client, userdata, msg):
    payload = msg.payload.decode("utf-8")
    print(f"\n📡 [PACKET RECEIVED]: {payload}")
    process_scan(payload)

# Boot up the client
client = mqtt.Client(f"Univ_Backend_{uuid.uuid4().hex[:6]}")
client.on_connect = on_connect
client.on_message = on_message

print("🚀 Booting Multi-Class Telemetry Daemon...")
client.connect(BROKER, PORT, 60)
client.loop_forever()