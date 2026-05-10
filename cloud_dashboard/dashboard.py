import streamlit as st
import sqlite3
import pandas as pd
import time
import json
import paho.mqtt.publish as publish

st.set_page_config(page_title="Biometric SIS", page_icon="🛡️", layout="wide")
st.title("🛡️ Enterprise Student Information System")

# Helper Functions
def run_query(query, params=()):
    conn = sqlite3.connect("university_system.db")
    cursor = conn.cursor()
    cursor.execute(query, params)
    conn.commit()
    conn.close()

def fetch_data(query, params=()):
    conn = sqlite3.connect("university_system.db")
    df = pd.read_sql_query(query, conn, params=params)
    conn.close()
    return df

# Get Current Active Course from the database
active_course_df = fetch_data("SELECT Value FROM System_State WHERE Key = 'Active_Course'")
current_course = active_course_df.iloc[0]['Value'] if not active_course_df.empty else "None"

col1, col2 = st.columns([1, 4])
with col1:
    live_update = st.toggle("🔴 Live Auto-Sync", value=True)

# --- Added Tab 4 for Database Administration ---
tab1, tab2, tab3, tab4 = st.tabs(["📊 Live Attendance", "🔐 Enrollment Ledger", "⚙️ Make a Class", "⚠️ Database Admin"])

# ==========================================
# TAB 1: LIVE ATTENDANCE
# ==========================================
with tab1:
    st.subheader(f"Current Active Session: {current_course}")
    
    all_courses = fetch_data("SELECT Course_ID FROM Courses")['Course_ID'].tolist()
    new_active_course = st.selectbox("Switch Active Classroom Terminal:", all_courses, index=all_courses.index(current_course) if current_course in all_courses else 0)
    
    if new_active_course != current_course:
        run_query("UPDATE System_State SET Value = ? WHERE Key = 'Active_Course'", (new_active_course,))
        st.rerun()

    # --- NEW FEATURE: Start Session / Clear Logs ---
    st.divider()
    colA, colB = st.columns([3, 1])
    with colA:
        st.write(f"**Monitoring incoming biometric scans for {current_course}...**")
    with colB:
        if st.button(f"🔄 Start New Session (Clear {current_course} Logs)", use_container_width=True):
            # Deletes all previous attendance records for ONLY the currently active class
            run_query("DELETE FROM Attendance WHERE Course_ID = ?", (current_course,))
            st.success(f"Previous attendance for {current_course} wiped. Ready for new class scans!")
            time.sleep(1)
            st.rerun()

    attendance_query = """
        SELECT a.Timestamp, s.Name, a.Status
        FROM Attendance a
        JOIN Students s ON a.Student_ID = s.Student_ID
        WHERE a.Course_ID = ?
        ORDER BY a.Timestamp DESC
    """
    df_attendance = fetch_data(attendance_query, (current_course,))
    
    def highlight_status(val):
        if 'DENIED' in str(val): return 'color: #ff4b4b; font-weight: bold'
        if 'GRANTED' in str(val): return 'color: #09ab3b; font-weight: bold'
        return ''

    if df_attendance.empty:
        st.info(f"The ledger is clean. Awaiting hardware scans for {current_course}...")
    else:
        st.dataframe(df_attendance.style.map(highlight_status, subset=['Status']), width="stretch")

# ==========================================
# TAB 2: ENROLLMENT LEDGER
# ==========================================
with tab2:
    st.subheader("Student Database & Course Roster")
    
    c1, c2 = st.columns(2)
    with c1:
        st.write("**Registered Students**")
        st.dataframe(fetch_data("SELECT * FROM Students"), width="stretch")
    with c2:
        st.write("**Course Enrollments**")
        st.dataframe(fetch_data("SELECT * FROM Enrollments"), width="stretch")

    st.divider()
    
    # Two-Way Hardware Enrollment
    st.subheader("📡 Live Hardware Enrollment")
    st.info("Trigger the physical ESP32 scanner remotely to register a new fingerprint.")
    
    with st.form("hardware_enroll_form", clear_on_submit=True):
        new_student_id = st.text_input("New Student ID (e.g., 1002)")
        new_student_name = st.text_input("New Student Name")
        
        if st.form_submit_button("Initiate Sensor Enrollment"):
            if new_student_id and new_student_name:
                cmd_payload = json.dumps({
                    "command": "ENROLL_NEW_USER",
                    "student_id": new_student_id,
                    "name": new_student_name
                })
                
                try:
                    publish.single(
                        topic="berson/ece/biometric/cmd", 
                        payload=cmd_payload, 
                        hostname="broker.hivemq.com"
                    )
                    st.success(f"Command sent! Please place {new_student_name}'s finger on the glowing R307 sensor now.")
                except Exception as e:
                    st.error(f"Failed to send command to hardware: {e}")
            else:
                st.warning("Please fill in both fields.")
                
    # Assign Student to a Class
    st.divider()
    st.subheader("📚 Assign Student to a Class")
    st.info("Link a registered student to a specific course roster.")
    
    with st.form("assign_class_form", clear_on_submit=True):
        student_list = fetch_data("SELECT Student_ID, Name FROM Students")
        course_list = fetch_data("SELECT Course_ID, Course_Name FROM Courses")
        
        s_options = student_list['Student_ID'] + " - " + student_list['Name'] if not student_list.empty else []
        c_options = course_list['Course_ID'] + " - " + course_list['Course_Name'] if not course_list.empty else []
        
        selected_student = st.selectbox("Select Student:", s_options)
        selected_course = st.selectbox("Select Course:", c_options)
        
        if st.form_submit_button("Enroll Student in Class"):
            if selected_student and selected_course:
                s_id = selected_student.split(" - ")[0]
                c_id = selected_course.split(" - ")[0]
                
                try:
                    run_query("INSERT INTO Enrollments (Student_ID, Course_ID) VALUES (?, ?)", (s_id, c_id))
                    st.success(f"✅ Successfully enrolled {selected_student.split(' - ')[1]} into {c_id}!")
                except sqlite3.IntegrityError:
                    st.warning("⚠️ This student is already enrolled in this class.")

# ==========================================
# TAB 3: MAKE A CLASS
# ==========================================
with tab3:
    st.subheader("Course Database")
    st.dataframe(fetch_data("SELECT * FROM Courses"), width="stretch")
    
    st.divider()
    st.subheader("Create New Course")
    with st.form("course_form", clear_on_submit=True):
        c_id = st.text_input("Course ID (e.g., CS101)")
        c_name = st.text_input("Course Name")
        c_room = st.text_input("Room ID")
        if st.form_submit_button("Create Course"):
            run_query("INSERT INTO Courses VALUES (?, ?, ?)", (c_id, c_name, c_room))
            st.success(f"Course {c_id} Created!")

# ==========================================
# TAB 4: DATABASE ADMIN (DELETIONS)
# ==========================================
with tab4:
    st.error("⚠️ Danger Zone: Destructive Database Actions")
    st.write("Use these controls to clean up test data or remove old students/courses. Deleting entities here will securely cascade and clean up their associated attendance logs.")
    
    c_admin1, c_admin2 = st.columns(2)
    
    with c_admin1:
        st.subheader("🗑️ Delete Student")
        admin_student_list = fetch_data("SELECT Student_ID, Name FROM Students")
        if not admin_student_list.empty:
            del_student = st.selectbox("Select Student to Permanently Delete:", admin_student_list['Student_ID'] + " - " + admin_student_list['Name'])
            if st.button("Drop Student from System"):
                s_id = del_student.split(" - ")[0]
                run_query("DELETE FROM Students WHERE Student_ID = ?", (s_id,))
                run_query("DELETE FROM Enrollments WHERE Student_ID = ?", (s_id,))
                run_query("DELETE FROM Attendance WHERE Student_ID = ?", (s_id,))
                st.success("Student completely removed from the system.")
                time.sleep(1)
                st.rerun()
        else:
            st.info("No students in database.")

    with c_admin2:
        st.subheader("🗑️ Delete Course")
        admin_course_list = fetch_data("SELECT Course_ID FROM Courses")
        if not admin_course_list.empty:
            del_course = st.selectbox("Select Course to Permanently Delete:", admin_course_list['Course_ID'])
            if st.button("Drop Course from System"):
                run_query("DELETE FROM Courses WHERE Course_ID = ?", (del_course,))
                run_query("DELETE FROM Enrollments WHERE Course_ID = ?", (del_course,))
                run_query("DELETE FROM Attendance WHERE Course_ID = ?", (del_course,))
                # Failsafe: If the active course was just deleted, reset to something else or None
                active = fetch_data("SELECT Value FROM System_State WHERE Key = 'Active_Course'").iloc[0]['Value']
                if active == del_course:
                    run_query("UPDATE System_State SET Value = 'None' WHERE Key = 'Active_Course'")
                st.success("Course completely removed from the system.")
                time.sleep(1)
                st.rerun()
        else:
            st.info("No courses in database.")
            
    st.divider()
    st.subheader("🧨 Global Reset")
    if st.button("Wipe ALL Attendance Records (All Classes)", type="primary"):
        run_query("DELETE FROM Attendance")
        st.success("Global attendance ledger wiped clean. Every class is now reset.")
        time.sleep(1.5)
        st.rerun()

if live_update:
    time.sleep(1.5)
    st.rerun()