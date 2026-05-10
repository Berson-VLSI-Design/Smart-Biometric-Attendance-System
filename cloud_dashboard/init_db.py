import sqlite3
import os

# Delete old database to prevent schema conflicts during testing
if os.path.exists("university_system.db"):
    os.remove("university_system.db")

def initialize_database():
    conn = sqlite3.connect("university_system.db")
    cursor = conn.cursor()

    # 1. Students Table
    cursor.execute('''CREATE TABLE Students (Student_ID TEXT PRIMARY KEY, Name TEXT, Fingerprint_ID INTEGER)''')

    # 2. Courses Table
    cursor.execute('''CREATE TABLE Courses (Course_ID TEXT PRIMARY KEY, Course_Name TEXT, Room_ID TEXT)''')

    # 3. Enrollment (Junction Table: Who is in what class)
    cursor.execute('''CREATE TABLE Enrollments (Student_ID TEXT, Course_ID TEXT, FOREIGN KEY(Student_ID) REFERENCES Students(Student_ID), FOREIGN KEY(Course_ID) REFERENCES Courses(Course_ID))''')

    # 4. Attendance Ledger
    cursor.execute('''CREATE TABLE Attendance (Log_ID INTEGER PRIMARY KEY AUTOINCREMENT, Timestamp DATETIME DEFAULT CURRENT_TIMESTAMP, Student_ID TEXT, Course_ID TEXT, Status TEXT)''')

    # 5. System State (Shared state for UI and Backend synchronization)
    cursor.execute('''CREATE TABLE System_State (Key TEXT PRIMARY KEY, Value TEXT)''')

    # --- SEED THE DATABASE ---
    cursor.execute("INSERT INTO Students VALUES ('1001', 'Test Student', 1)")
    cursor.execute("INSERT INTO Courses VALUES ('ECE401', 'VLSI Design', 'LAB_A')")
    cursor.execute("INSERT INTO Courses VALUES ('SWE501', 'Fundamentals of Software Engineering', 'LAB_B')")
    cursor.execute("INSERT INTO Enrollments VALUES ('1001', 'ECE401')")
    cursor.execute("INSERT INTO Enrollments VALUES ('1001', 'SWE501')")
    cursor.execute("INSERT INTO System_State VALUES ('Active_Course', 'SWE501')")

    conn.commit()
    conn.close()
    print("✅ Relational Database successfully built with multi-class architecture!")

if __name__ == "__main__":
    initialize_database()