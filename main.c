/*
 * External Functions I Used:
 *
 * strlen(str) -> int
 * - Takes a string and returns its length.
 *
 * fprintf(file, format, ...) -> int
 * - Writes formatted text directly into a file (like printf, but for files).
 *
 * sscanf(str, format, ...) -> int
 * - Reads a string and extracts variables (like ints or chars) from it.
 *
 * strcmp(str1, str2) -> int
 * - Compares two strings. Returns 0 if they are exactly the same.
 *
 * strcpy(dest, src) -> char*
 * - Copies the text from one string variable to another.
 *
 * memset(ptr, value, size) -> void*
 * - Fills a block of memory with a specific value (I use this to clear buffers with zeros).
 *
 * fseek(file, offset, origin) -> int
 * - Moves the file cursor to a specific byte location (needed for jumping to specific pages).
 *
 * ftell(file) -> long
 * - Returns the current position of the cursor in the file (in bytes).
 *
 * memcpy(dest, src, size) -> void*
 * - Copies raw bytes from one memory location to another.
 *
 * ctime(time_ptr) -> char*
 * - Converts a raw timestamp into a readable date string.
 *
 * snprintf(buffer, size, format, ...) -> int
 * - Prints formatted text into a string buffer safely (so it doesn't overflow).
 *
 * goto label;
 * - Jumps to a specific part of the code (I use this to jump to cleanup code on errors).
 *
 * Why open file in binary mode ("rb" / "wb")?
 * In standard text mode, Windows secretly converts every newline (\n) into TWO characters (\r\n).
 * This adds an invisible extra byte to every single row I write.
 * My Storage Manager relies on exact math: fseek(Page_ID * Page_Size).
 * This math assumes every page is EXACTLY the defined size (example: 200 bytes).
 *
 * If I used text mode, the file would grow slightly larger than my math predicts.
 * When I try to jump to Page 10, I would land 10 bytes short of the real location.
 * I would end up reading the middle of a previous record instead of the start of the new one,
 * loading garbage data and crashing the parser.
 *
 * Binary mode forces the OS to write EXACTLY what I tell it (raw bytes), preventing this drift.
 * 
 */


#pragma region Libraries

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <time.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>

#pragma endregion


#pragma region Tables Structures

#pragma region Database Schema Constants

// Increased all by +1 to accommodate the Null Terminator (\0)
#define ID_LEN 21
#define MAX_NAME 51
#define MAX_EMAIL 101
#define MAX_PHONE 16
#define MAX_MODEL 51
#define MAX_MSG 256
#define MAX_LOC 101

#pragma endregion

#pragma region Enums

// Defines the physical arrangement of the parking area.
typedef enum {
    LAYOUT_LINEAR,  // Single row (example: street parking)
    LAYOUT_GRID,    // Rows and columns (example: open lot)
    LAYOUT_GARAGE   // Multi-level structure
} LayoutType;

// Tracks the current operational status of a specific slot.
typedef enum {
    SLOT_AVAILABLE,     // Empty and ready for a car
    SLOT_OCCUPIED,      // Currently holding a vehicle
    SLOT_MAINTENANCE    // Closed for repairs/cleaning
} SlotStatus;

// Hardware status for the IoT devices monitoring slots.
typedef enum {
    SENSOR_ACTIVE,      // Working and sending data
    SENSOR_OFFLINE,     // No signal / Power loss
    SENSOR_MAINTENANCE  // Manually disabled for service
} SensorStatus;

// Lifecycle of a parking transaction.
typedef enum {
    SESSION_ACTIVE,     // Vehicle is currently parked (Clock ticking)
    SESSION_COMPLETED,  // Vehicle left, payment processed
    SESSION_CANCELLED   // Entry denied or error occurred
} SessionStatus;

// Categories for system messages sent to users.
typedef enum {
    NOTIF_ALERT,    // Critical (example: "Time expiring in 5 mins")
    NOTIF_RECEIPT,  // Financial (example: "Payment successful")
    NOTIF_WARNING   // Policy (example: "Unauthorized parking attempt")
} NotificationType;

// Used for generic functions or UI switches to identify the object type.
typedef enum {
    ENTITY_USER,
    ENTITY_VEHICLE,
    ENTITY_SESSION,
    ENTITY_SLOT,
    ENTITY_SENSOR,
    ENTITY_ZONE,
    ENTITY_NOTIFICATION,
    ENTITY_COMPANY
} EntityType;

#pragma endregion

#pragma region Tables Data Structs

typedef struct {
    char id[ID_LEN];                // [PK] Company ID (First member for Generic Casting)
    char company_name[MAX_NAME];    // Unique Name
    int building_number;            // Physical location identifier

    bool is_active; //(True = Exists, False = Deleted)
} CompanyData;

typedef struct {
    char id[ID_LEN];                // [PK] User ID (example: "999")
    char company_id[ID_LEN];        // [FK] References CompanyData.id. "0" if Student/Visitor.

    char first_name[MAX_NAME];
    char last_name[MAX_NAME];
    char phone_number[MAX_PHONE];
    char email[MAX_EMAIL];

    // Role Flags (Used for access control logic)
    // NOTE: When parsing these with fscanf or sscanf, read into a temp 'int' first, then assign here.
    // Cannot use %d with bool directly because %d writes 4 bytes into a 1-byte variable, overwriting adjacent flags.
    // Must read into a temporary 'int' first to prevent memory corruption (buffer overflow).
    bool is_student;
    bool is_employee;
    bool is_rizup_member;
    bool is_visitor;

    bool is_active; //(True = Exists, False = Deleted)
} UserData;

typedef struct {
    char id[ID_LEN];                // [PK] Plate Number (example: "50-12345")
    char user_id[ID_LEN];           // [FK] References UserData.id (Owner)
    char manufacturer[MAX_NAME];    // example: "Toyota"
    char model[MAX_MODEL];          // example: "Corolla"
    char color[MAX_NAME];           // example: "White"

    bool is_active; //(True = Exists, False = Deleted)
} VehicleData;

typedef struct {
    char id[ID_LEN];                // [PK] Zone ID (example: "Z-01")
    char zone_name[MAX_NAME];       // Display name
    char location[MAX_LOC];         // Description of location
    int capacity;                   // Total slots
    double hourly_rate;             // Fee per hour (Precision updated to double)

    // Access restrictions (Format: HHMM, example: 800 = 8:00 AM, 1800 = 6:00 PM)
    int restricted_start_time;
    int restricted_end_time;

    LayoutType layout_type;         // [ENUM] Physical layout style

    bool is_active; //(True = Exists, False = Deleted)
} ParkingZoneData;

typedef struct {
    char id[ID_LEN];                // [PK] Slot ID (Combined Unique ID, example: "Z01-A-12")
    char zone_id[ID_LEN];           // [FK] References ParkingZoneData.id

    // Reservations
    char assigned_company_id[ID_LEN]; // [FK] Exclusive to company ("0" if public)
    char assigned_user_id[ID_LEN];    // [FK] Reserved for specific user ("0" if public)

    char row;                       // Physical Row ('A', 'B', 'C')
    int column;                     // Physical Column (1, 2, 3)
    int number;                     // Sequential Number
    SlotStatus status;              // [ENUM] Occupied/Available/Maintenance

    bool is_active; //(True = Exists, False = Deleted)
} ParkingSlotData;

typedef struct {
    char id[ID_LEN];                // [PK] Sensor Hardware ID
    char slot_id[ID_LEN];           // [FK] References ParkingSlotData.id
    bool is_occupied;               // Real-time status
    time_t last_ping;               // Watchdog timestamp (to detect offline sensors)
    int battery_level;              // Percentage (0-100)
    SensorStatus status;            // [ENUM] Hardware health

    bool is_active; //(True = Exists, False = Deleted)
} SensorData;

typedef struct {
    char id[ID_LEN];                // [PK] Transaction ID
    char user_id[ID_LEN];           // [FK] Who parked
    char slot_id[ID_LEN];           // [FK] Where

    char cached_user_name[50];      // name at time of parking, in case the user gets hard deleted we still know the history of who parked.
    char vehicle_plate[ID_LEN];     // [FK] Which car

    time_t start_time;              // Entry timestamp
    time_t end_time;                // Exit timestamp (0 if currently parked)
    double total_fee;               // Calculated upon exit
    SessionStatus status;           // [ENUM] State of the session

    bool is_active; //(True = Exists, False = Deleted)
} ParkingSessionData;

typedef struct {
    char id[ID_LEN];                // [PK] Notification ID
    char user_id[ID_LEN];           // [FK] Recipient
    char message[MAX_MSG];          // Content
    time_t sent_time;               // Timestamp
    NotificationType type;          // [ENUM] Category
    bool is_read;                   // Read receipt flag

    bool is_active; //(True = Exists, False = Deleted)
} NotificationData;

#pragma endregion

#pragma endregion


#pragma region Tables Parsing and Writing Functions
/*
 * Purpose:
 * These functions bridge the gap between our in-memory Structs and the CSV file storage.
 * They are designed to be stored in the generic 'TableManager' struct and called blindly
 * by the Storage Engine.
 *
 * 1. The Writers:
 * - Signature: void (*WriteFunc)(FILE *fp, void *data)
 * - Logic:
 * a) Casts the generic 'void *data' back to the specific struct type (Example: UserData*).
 * b) Uses 'fprintf' with fixed-width formatting (Example: %-20s) to write to disk.
 *
 * 2. The Parser:
 * - Signature: void *(*ParseFunc)(char *line)
 * - Logic:
 * a) Allocates memory for the specific struct using 'calloc'.
 * b) Uses 'sscanf' to extract fields from the CSV line.
 * c) CRITICAL: Reads Bools/Enums into temporary 'int' variables first.
 * (Directly reading into a bool/char via %d can cause memory corruption).
 * d) Calls 'trim_whitespace' to remove padding spaces from fixed-width strings.
 * e) Returns the struct as a generic 'void *'.
 *
 * 3. Foreign Key Extractors:
 * - Helper functions used by the Indexer to quickly grab a specific column (like CompanyID)
 *   without the overhead of parsing the entire row.
 */

/*
 * 1. Parser Format (sscanf): "%[^,],%[^,],%d,%d"
 * %[^,] : Reads a string until a comma is found.
 * - [^,] defines a "scan set" of "NOT comma".
 * - Stops reading at the comma
 * ,     : Matches the literal comma separator in the string.
 * %d    : Reads a standard base-10 integer.
 *
 * 2. Writer Format (sprintf): "%-20s,%-50s,%010d,%d"
 * %-20s : Writes a string inside a fixed 20-byte field.
 * - '-' flag: Left-aligns the text.
 * - Pads remaining space with spaces on the right.
 * %010d : Writes an integer inside a fixed 10-byte field.
 * - '0' flag: Pads with leading zeros (example: "0000000123").
 * - Crucial fix for sscanf, which fails on space-padded integers.
 * %d    : Writes a standard integer (no specific width).
 */

// This is a string trimmer helper function that removes whitespace at the end of a string created by Fixed-Width padding.
void trim_whitespace(char *str) {
    if (!str) return;                    // Safety check: exit if the pointer is NULL
    int n = strlen(str);                 // Get the current length of the string
    while (n > 0 && str[n - 1] == ' ') { // While there are characters and the last one is a space
        str[n - 1] = '\0';               // Replace that space with a null terminator (ending the string)
        n--;                             // Move the index back one position to check the next character
    }
}

#pragma region Company

void company_writer(char *dest, void *data) {
    CompanyData *c = (CompanyData *) data;
    sprintf(dest, "%-20s,%-50s,%010d,%d\n",
            c->id, c->company_name, c->building_number, c->is_active);
}

void *company_parser(char *line) {
    CompanyData *c = (CompanyData *) calloc(1, sizeof(CompanyData));
    int is_a;

    int fields = sscanf(line, "%[^,],%[^,],%d,%d",
                        c->id, c->company_name, &c->building_number, &is_a);

    c->is_active = is_a;
    trim_whitespace(c->id);
    trim_whitespace(c->company_name);

    if (fields < 4) {
        free(c);
        return NULL;
    }
    return c;
}

bool company_check_active(void *data) {
    return ((CompanyData *) data)->is_active;
}

void company_set_active(void *data, bool status) {
    ((CompanyData *) data)->is_active = status;
}

#pragma endregion

#pragma region User

void user_writer(char *dest, void *data) {
    UserData *u = (UserData *) data;
    sprintf(dest, "%-20s,%-20s,%-50s,%-50s,%-15s,%-100s,%d,%d,%d,%d,%d\n",
            u->id, u->company_id, u->first_name, u->last_name,
            u->phone_number, u->email,
            u->is_student, u->is_employee, u->is_rizup_member, u->is_visitor,
            u->is_active);
}

void *user_parser(char *line) {
    UserData *u = (UserData *) calloc(1, sizeof(UserData));
    int is_s, is_e, is_r, is_v, is_a;

    int fields = sscanf(line, "%[^,],%[^,],%[^,],%[^,],%[^,],%[^,],%d,%d,%d,%d,%d",
                        u->id, u->company_id, u->first_name, u->last_name,
                        u->phone_number, u->email,
                        &is_s, &is_e, &is_r, &is_v, &is_a);

    u->is_student = is_s;
    u->is_employee = is_e;
    u->is_rizup_member = is_r;
    u->is_visitor = is_v;
    u->is_active = is_a;

    trim_whitespace(u->id);
    trim_whitespace(u->company_id);
    trim_whitespace(u->first_name);
    trim_whitespace(u->last_name);
    trim_whitespace(u->phone_number);
    trim_whitespace(u->email);

    if (fields < 11) {
        free(u);
        return NULL;
    }
    return u;
}

void extract_user_company_fk(char *line, char *out_buffer) {
    sscanf(line, "%*[^,],%[^,]", out_buffer);
    trim_whitespace(out_buffer);
}

bool user_check_active(void *data) {
    return ((UserData *) data)->is_active;
}

void user_set_active(void *data, bool status) {
    ((UserData *) data)->is_active = status;
}

#pragma endregion

#pragma region Vehicle

void vehicle_writer(char *dest, void *data) {
    VehicleData *v = (VehicleData *) data;
    sprintf(dest, "%-20s,%-20s,%-50s,%-50s,%-50s,%d\n",
            v->id, v->user_id, v->manufacturer, v->model, v->color, v->is_active);
}

void *vehicle_parser(char *line) {
    VehicleData *v = (VehicleData *) calloc(1, sizeof(VehicleData));
    int is_a;

    int fields = sscanf(line, "%[^,],%[^,],%[^,],%[^,],%[^,],%d",
                        v->id, v->user_id, v->manufacturer, v->model, v->color, &is_a);

    v->is_active = is_a;
    trim_whitespace(v->id);
    trim_whitespace(v->user_id);
    trim_whitespace(v->manufacturer);
    trim_whitespace(v->model);
    trim_whitespace(v->color);

    if (fields < 6) {
        free(v);
        return NULL;
    }
    return v;
}

void extract_vehicle_user_fk(char *line, char *out_buffer) {
    sscanf(line, "%*[^,],%[^,]", out_buffer);
    trim_whitespace(out_buffer);
}

bool vehicle_check_active(void *data) {
    return ((VehicleData *) data)->is_active;
}

void vehicle_set_active(void *data, bool status) {
    ((VehicleData *) data)->is_active = status;
}

#pragma endregion

#pragma region Zone

void zone_writer(char *dest, void *data) {
    ParkingZoneData *z = (ParkingZoneData *) data;
    sprintf(dest, "%-20s,%-50s,%-100s,%010d,%010.2f,%04d,%04d,%d,%d\n",
            z->id, z->zone_name, z->location, z->capacity,
            z->hourly_rate, z->restricted_start_time,
            z->restricted_end_time, (int) z->layout_type, z->is_active);
}

void *zone_parser(char *line) {
    ParkingZoneData *z = (ParkingZoneData *) calloc(1, sizeof(ParkingZoneData));
    int layout_temp;
    int is_a;

    int fields = sscanf(line, "%[^,],%[^,],%[^,],%d,%lf,%d,%d,%d,%d",
                        z->id, z->zone_name, z->location, &z->capacity,
                        &z->hourly_rate, &z->restricted_start_time,
                        &z->restricted_end_time, &layout_temp, &is_a);

    z->layout_type = (LayoutType) layout_temp;
    z->is_active = is_a;
    trim_whitespace(z->id);
    trim_whitespace(z->zone_name);
    trim_whitespace(z->location);

    if (fields < 9) {
        free(z);
        return NULL;
    }
    return z;
}

bool zone_check_active(void *data) {
    return ((ParkingZoneData *) data)->is_active;
}

void zone_set_active(void *data, bool status) {
    ((ParkingZoneData *) data)->is_active = status;
}

#pragma endregion

#pragma region Slot

void slot_writer(char *dest, void *data) {
    ParkingSlotData *s = (ParkingSlotData *) data;
    sprintf(dest, "%-20s,%-20s,%-20s,%-20s,%c,%05d,%05d,%d,%d\n",
            s->id, s->zone_id, s->assigned_company_id, s->assigned_user_id,
            s->row, s->column, s->number, (int) s->status, s->is_active);
}

void *slot_parser(char *line) {
    ParkingSlotData *s = (ParkingSlotData *) calloc(1, sizeof(ParkingSlotData));
    int status_temp;
    int is_a;

    int fields = sscanf(line, "%[^,],%[^,],%[^,],%[^,],%c,%d,%d,%d,%d",
                        s->id, s->zone_id, s->assigned_company_id, s->assigned_user_id,
                        &s->row, &s->column, &s->number, &status_temp, &is_a);

    s->status = (SlotStatus) status_temp;
    s->is_active = is_a;

    trim_whitespace(s->id);
    trim_whitespace(s->zone_id);
    trim_whitespace(s->assigned_company_id);
    trim_whitespace(s->assigned_user_id);

    if (fields < 9) {
        free(s);
        return NULL;
    }
    return s;
}

void extract_slot_zone_fk(char *line, char *out_buffer) {
    sscanf(line, "%*[^,],%[^,]", out_buffer);
    trim_whitespace(out_buffer);
}

void extract_slot_company_fk(char *line, char *out_buffer) {
    sscanf(line, "%*[^,],%*[^,],%[^,]", out_buffer);
    trim_whitespace(out_buffer);
}

void extract_slot_user_fk(char *line, char *out_buffer) {
    sscanf(line, "%*[^,],%*[^,],%*[^,],%[^,]", out_buffer);
    trim_whitespace(out_buffer);
}

bool slot_check_active(void *data) {
    return ((ParkingSlotData *) data)->is_active;
}

void slot_set_active(void *data, bool status) {
    ((ParkingSlotData *) data)->is_active = status;
}

#pragma endregion

#pragma region Sensor

void sensor_writer(char *dest, void *data) {
    SensorData *s = (SensorData *) data;
    sprintf(dest, "%-20s,%-20s,%d,%020lld,%03d,%d,%d\n",
            s->id, s->slot_id, s->is_occupied, (long long) s->last_ping,
            s->battery_level, (int) s->status, s->is_active);
}

void *sensor_parser(char *line) {
    SensorData *s = (SensorData *) calloc(1, sizeof(SensorData));
    int occ_temp, status_temp, is_a;
    long long time_temp;

    int fields = sscanf(line, "%[^,],%[^,],%d,%lld,%d,%d,%d",
                        s->id, s->slot_id, &occ_temp, &time_temp,
                        &s->battery_level, &status_temp, &is_a);

    s->last_ping = (time_t) time_temp;
    s->is_occupied = occ_temp;
    s->status = (SensorStatus) status_temp;
    s->is_active = is_a;

    trim_whitespace(s->id);
    trim_whitespace(s->slot_id);

    if (fields < 7) {
        free(s);
        return NULL;
    }
    return s;
}

void extract_sensor_slot_fk(char *line, char *out_buffer) {
    sscanf(line, "%*[^,],%[^,]", out_buffer);
    trim_whitespace(out_buffer);
}

bool sensor_check_active(void *data) {
    return ((SensorData *) data)->is_active;
}

void sensor_set_active(void *data, bool status) {
    ((SensorData *) data)->is_active = status;
}

#pragma endregion

#pragma region Session

void session_writer(char *dest, void *data) {
    ParkingSessionData *ps = (ParkingSessionData *) data;
    sprintf(dest, "%-20s,%-20s,%-50s,%-20s,%-20s,%020lld,%020lld,%010.2f,%d,%d\n",
            ps->id,
            ps->user_id,
            ps->cached_user_name,
            ps->vehicle_plate,
            ps->slot_id,
            (long long) ps->start_time,
            (long long) ps->end_time,
            ps->total_fee,
            (int) ps->status,
            ps->is_active);
}

void *session_parser(char *line) {
    ParkingSessionData *ps = (ParkingSessionData *) calloc(1, sizeof(ParkingSessionData));
    int status_temp, is_a;
    long long start_t, end_t;

    int fields = sscanf(line, "%[^,],%[^,],%[^,],%[^,],%[^,],%lld,%lld,%lf,%d,%d",
                        ps->id,
                        ps->user_id,
                        ps->cached_user_name, // <--- NEW FIELD LOADED
                        ps->vehicle_plate,
                        ps->slot_id,
                        &start_t,
                        &end_t,
                        &ps->total_fee,
                        &status_temp,
                        &is_a);

    ps->start_time = (time_t) start_t;
    ps->end_time = (time_t) end_t;
    ps->status = (SessionStatus) status_temp;
    ps->is_active = is_a;

    trim_whitespace(ps->id);
    trim_whitespace(ps->user_id);
    trim_whitespace(ps->cached_user_name);
    trim_whitespace(ps->vehicle_plate);
    trim_whitespace(ps->slot_id);

    if (fields < 10) {
        free(ps);
        return NULL;
    }
    return ps;
}

void extract_session_user_fk(char *line, char *out_buffer) {
    sscanf(line, "%*[^,],%[^,]", out_buffer);
    trim_whitespace(out_buffer);
}

void extract_session_vehicle_fk(char *line, char *out_buffer) {
    sscanf(line, "%*[^,],%*[^,],%*[^,],%[^,]", out_buffer);
    trim_whitespace(out_buffer);
}

void extract_session_slot_fk(char *line, char *out_buffer) {
    sscanf(line, "%*[^,],%*[^,],%*[^,],%*[^,],%[^,]", out_buffer);
    trim_whitespace(out_buffer);
}

bool session_check_active(void *data) {
    return ((ParkingSessionData *) data)->is_active;
}

void session_set_active(void *data, bool status) {
    ((ParkingSessionData *) data)->is_active = status;
}

#pragma endregion

#pragma region Notification

void notif_writer(char *dest, void *data) {
    NotificationData *n = (NotificationData *) data;
    sprintf(dest, "%-20s,%-20s,%-255s,%020lld,%d,%d,%d\n",
            n->id, n->user_id, n->message, (long long) n->sent_time,
            (int) n->type, n->is_read, n->is_active);
}

void *notif_parser(char *line) {
    NotificationData *n = (NotificationData *) calloc(1, sizeof(NotificationData));
    int type_temp, read_temp, is_a;
    long long time_temp;

    int fields = sscanf(line, "%[^,],%[^,],%[^,],%lld,%d,%d,%d",
                        n->id, n->user_id, n->message, &time_temp,
                        &type_temp, &read_temp, &is_a);

    n->sent_time = (time_t) time_temp;
    n->type = (NotificationType) type_temp;
    n->is_read = read_temp;
    n->is_active = is_a;

    trim_whitespace(n->id);
    trim_whitespace(n->user_id);
    trim_whitespace(n->message);

    if (fields < 7) {
        free(n);
        return NULL;
    }
    return n;
}

void extract_notif_user_fk(char *line, char *out_buffer) {
    sscanf(line, "%*[^,],%[^,]", out_buffer);
    trim_whitespace(out_buffer);
}

bool notification_check_active(void *data) {
    return ((NotificationData *) data)->is_active;
}

void notification_set_active(void *data, bool status) {
    ((NotificationData *) data)->is_active = status;
}

#pragma endregion

#pragma endregion


#pragma region Index Manager

#define INDEX_SIZE 100 //determines the size of the Hash Table (Array of Pointers).

#pragma region Indexing Nodes

// Example: "U-101" is at Line 5.
typedef struct PrimaryIndexNode {
    char key[ID_LEN];
    int record_index;               // The Line Number (0, 1, 2...)
    struct PrimaryIndexNode *next;  // Chain for collisions
} PrimaryIndexNode;

// Example: "Company-A" -> User at Line 5
typedef struct SecondaryIndexNode {
    char key[ID_LEN];               // Foreign Key (Example: "Company-A")
    int record_index;               // Points to the Line Number of the User
    struct SecondaryIndexNode *next;// Chain for collisions
} SecondaryIndexNode;

#pragma endregion

#pragma region Primary Index Tables

PrimaryIndexNode *user_index_table[INDEX_SIZE];
PrimaryIndexNode *vehicle_index_table[INDEX_SIZE];
PrimaryIndexNode *company_index_table[INDEX_SIZE];
PrimaryIndexNode *zone_index_table[INDEX_SIZE];
PrimaryIndexNode *slot_index_table[INDEX_SIZE];
PrimaryIndexNode *sensor_index_table[INDEX_SIZE];
PrimaryIndexNode *session_index_table[INDEX_SIZE];
PrimaryIndexNode *notification_index_table[INDEX_SIZE];

#pragma endregion

#pragma region Secondary Index Tables

SecondaryIndexNode *fk_user_company[INDEX_SIZE];
SecondaryIndexNode *fk_vehicle_owner[INDEX_SIZE];
SecondaryIndexNode *fk_notification_user[INDEX_SIZE];
SecondaryIndexNode *fk_session_user[INDEX_SIZE];
SecondaryIndexNode *fk_session_vehicle[INDEX_SIZE];
SecondaryIndexNode *fk_session_slot[INDEX_SIZE];
SecondaryIndexNode *fk_slot_zone[INDEX_SIZE];
SecondaryIndexNode *fk_slot_company[INDEX_SIZE];
SecondaryIndexNode *fk_slot_user[INDEX_SIZE];
SecondaryIndexNode *fk_sensor_slot[INDEX_SIZE];

#pragma endregion

#pragma region Tables Row Sizes Constants

/*
 * Fixed records sizes for paging and direct access
 * Calculation: Sum of Field Widths + Number of Commas + 1 Newline (\n)
 *
 * Data Type      Width Allocated
 * ------------------------------
 * ID_LEN         20 chars
 * MAX_NAME       50 chars
 * int            10 chars
 * double         10 chars
 * bool / enum    1 char
 * time_t         20 chars
 * Newline        1 char
 */

// 20(ID) + 50(Name) + 10(Bldg) + 1(Bool) + 3(Commas) + 1(\n) = 85
#define ROW_SIZE_COMPANY 85

// 255(Strings) + 5(Bools) + 10(Commas) + 1(\n) = 271
#define ROW_SIZE_USER 271

// 190(Strings) + 1(Bool) + 5(Commas) = 196
#define ROW_SIZE_VEHICLE 197

// 200(Fields) + 8(Commas) = 208
#define ROW_SIZE_ZONE 209

// 93(Fields) + 8(Commas) + 1(\n) = 102 (+3 bytes safety buffer)
#define ROW_SIZE_SLOT 103

// 66(Fields) + 6(Commas) + 1(\n) = 73 (+2 bytes safety buffer)
#define ROW_SIZE_SENSOR 75

// 182(Fields) + 9(Commas) + 1(\n) = 192 (+3 bytes safety buffer)
#define ROW_SIZE_SESSION 193

// 318(Fields) + 6(Commas) + 1(\n) = 325 (+5 bytes safety buffer)
#define ROW_SIZE_NOTIFICATION 326

#pragma endregion

#pragma region Page Size Constants

/*
 * Page Sizes
 * Logic: Each Page holds exactly 10 records.
 * This allows the Buffer Manager to fetch a block of 10 items at once.
 * */

#define RECORDS_PER_PAGE 10

// Calculated Sizes (Row Size * 10)
#define PAGE_SIZE_COMPANY       (ROW_SIZE_COMPANY * RECORDS_PER_PAGE)
#define PAGE_SIZE_USER          (ROW_SIZE_USER * RECORDS_PER_PAGE)
#define PAGE_SIZE_VEHICLE       (ROW_SIZE_VEHICLE * RECORDS_PER_PAGE)
#define PAGE_SIZE_ZONE          (ROW_SIZE_ZONE * RECORDS_PER_PAGE)
#define PAGE_SIZE_SLOT          (ROW_SIZE_SLOT * RECORDS_PER_PAGE)
#define PAGE_SIZE_SENSOR        (ROW_SIZE_SENSOR * RECORDS_PER_PAGE)
#define PAGE_SIZE_SESSION       (ROW_SIZE_SESSION * RECORDS_PER_PAGE)
#define PAGE_SIZE_NOTIFICATION  (ROW_SIZE_NOTIFICATION * RECORDS_PER_PAGE)

#pragma endregion

#pragma region Hash Function

int get_hash_index(char *str) {
    int sum = 0;
    // Loop through string and add up ASCII codes
    for (int i = 0; str[i] != '\0'; i++) {
        sum += str[i];
    }

    // Fit result into array bounds (0 to 99)
    return sum % INDEX_SIZE;
}

#pragma endregion

#pragma region Functions

// Adds a new ID and its Line Number to the Primary Hash Table (Index)
void index_insert_primary(PrimaryIndexNode **table, char *key, int record_index) {
    int idx = get_hash_index(key); // Calculate bucket index (0-99) using the hash function

    PrimaryIndexNode *new_node = (PrimaryIndexNode *) malloc(
            sizeof(PrimaryIndexNode)); // Allocate RAM for the new index node

    strcpy(new_node->key, key);  // Copy the ID string (Key) into the new node
    new_node->record_index = record_index; // Store the Line Number (Value) where the data lives

    new_node->next = table[idx];  // Link the new node to the existing chain (Collision handling)

    table[idx] = new_node; // Update the bucket head to point to this new node (Insert at Front)
}

// Searches for an ID in the Hash Table and returns its Line Number
int index_get_record_index(PrimaryIndexNode **table, char *key) {
    int idx = get_hash_index(key); // Calculate the bucket index (0-99) where this key should live
    PrimaryIndexNode *current = table[idx]; // Start looking at the head of the chain (Linked List) in that bucket

    // Traverse the chain (in case multiple IDs hashed to the same slot)
    while (current != NULL) {
        if (strcmp(current->key, key) == 0) { // Compare the stored Key with the Search Key
            return current->record_index; // Found: Return the Line Number where the data is stored
        }
        current = current->next; // Not this one? Move to the next node in the chain
    }
    return -1; // Scanned the entire chain and didn't find the ID (Record doesn't exist)
}

// Adds a Foreign Key mapping (Example: CompanyID -> User Line Number) to the Secondary Index
void index_insert_secondary(SecondaryIndexNode **table, char *fk, int record_index) {
    int idx = get_hash_index(fk); // Calculate bucket index (0-99) using the foreign key
    SecondaryIndexNode *new_node = (SecondaryIndexNode *) malloc(
            sizeof(SecondaryIndexNode)); // Allocate RAM for the new index node
    strcpy(new_node->key, fk); // Copy the Foreign Key string (Example: "C-101")
    new_node->record_index = record_index; // Store the Line Number of the record that has this FK
    new_node->next = table[idx]; // Link the new node to the existing chain (Collision handling)
    table[idx] = new_node; // Update the bucket head to point to this new node
}

// Searches for all records matching a Foreign Key (Example: all Users in "Company-A")
// Returns: A dynamically allocated array of Line Numbers (Caller must free it)
int *index_get_secondary_results(SecondaryIndexNode **table, char *fk, int *out_count) {
    int idx = get_hash_index(fk); // Calculate bucket index (0-99) using the foreign key
    SecondaryIndexNode *current = table[idx]; // Start looking at the head of the chain in that bucket

    // Count how many times this Foreign Key appears
    int count = 0;
    SecondaryIndexNode *temp = current;
    while (temp != NULL) {
        if (strcmp(temp->key, fk) == 0) { // Does this node match the Company ID we want?
            count++; // Yes, increment the counter
        }
        temp = temp->next; // Move to the next node
    }

    *out_count = count; // Tell the caller how many results we found
    if (count == 0) return NULL; // No matches? Return NULL immediately

    // Collect the actual Line Numbers
    int *results = (int *) malloc(count * sizeof(int)); // Allocate exactly enough RAM for the list of Line Numbers
    int i = 0;
    while (current != NULL) {
        if (strcmp(current->key, fk) == 0) { // Found a match again
            results[i++] = current->record_index; // Save the Line Number into our array
        }
        current = current->next; // Move to the next node
    }

    return results; // Return the list
}

// Removes a specific Foreign Key mapping (Example: Removing User from Old Company)
void index_remove_secondary(SecondaryIndexNode **table, char *fk, int record_index) {
    int idx = get_hash_index(fk); // Find the bucket
    SecondaryIndexNode *current = table[idx];
    SecondaryIndexNode *prev = NULL;

    while (current != NULL) {
        // We must match BOTH the Foreign Key AND the specific Line Number
        if (strcmp(current->key, fk) == 0 && current->record_index == record_index) {

            // Found it. Unlink it from the chain.
            if (prev == NULL) {
                // It was the head of the list
                table[idx] = current->next;
            } else {
                // It was in the middle/end
                prev->next = current->next;
            }

            free(current); // Free the node memory
            return; // Done
        }
        prev = current;
        current = current->next;
    }
}

#pragma endregion

#pragma endregion


#pragma region Lock Manager

#pragma region Lock Table Definetion

#define TOTAL_TABLES 8

typedef enum {
    LOCK_FREE,      // Resource is available
    SHARED_LOCK,    // S-Lock (Read): Multiple readers allowed, No writers
    EXECUTE_LOCK    // X-Lock (Write): Single writer only, No readers
} LockMode;

typedef enum {
    STATUS_GRANTED,
    STATUS_ERROR
} LockStatus;

// Transaction node, represents a single Transaction waiting for or holding a lock.
typedef struct {
    pthread_t thread_id; // thread ID
    LockMode mode; // What do they want? (READ or WRITE)
    struct TransactionNode *next; // Linked list pointer
} TransactionNode;

// Lock node, represents the Lock State for a specific Table. The rows of the lock table.
typedef struct LockNode {
    EntityType table_type;  // The Key (example: ENTITY_USER)
    LockMode current_mode;  // Is the table currently Shared, Exclusive, or Free?

    // This is the holders stack
    TransactionNode *holders_head;    // List of threads currently using the table

    // This is the waiters queue
    TransactionNode *waiters_head;    // List of threads blocked and waiting
    TransactionNode *waiters_tail;    // Pointer to end of wait queue (for FIFO insertion)

} LockNode;

// The Global Lock Table
LockNode *lock_table[TOTAL_TABLES];

#pragma endregion

#pragma region Queue & Stack Management

// Adds a thread to the end of the list.
// - For Waiters: Acts as a FIFO Queue (First-In, First-Out) to ensure fairness.
// - For Holders: Acts as a list of current owners (Order doesn't matter, just storage).
void queue_stack_push(TransactionNode **head, TransactionNode **tail, pthread_t tid, LockMode mode) {
    // 1. Create Node
    TransactionNode *new_node = (TransactionNode *) malloc(sizeof(TransactionNode));
    new_node->thread_id = tid;
    new_node->mode = mode;
    new_node->next = NULL;

    // 2. Handle Empty List
    if (*head == NULL) {
        *head = new_node;
        if (tail) *tail = new_node;
    }
        // 3. Handle Non-Empty List (Append to End)
    else {
        // Fast Path: If we have a valid tail pointer, add directly (O(1))
        if (tail && *tail) {
            (*tail)->next = new_node;
            *tail = new_node;
        }
            // Slow Path: Scan to find the end (O(N)), safety fallback
        else {
            TransactionNode *temp = *head;
            while (temp->next) temp = temp->next;
            temp->next = new_node;
            if (tail) *tail = new_node;
        }
    }
}

// Finds and removes a specific thread from the list.
// Used when a transaction releases a lock (remove from Holders)
// or aborts while waiting (remove from Waiters).
void queue_stack_remove(TransactionNode **head, pthread_t tid) {
    TransactionNode *current = *head;
    TransactionNode *prev = NULL;

    while (current != NULL) {
        // Use pthread_equal for portable thread ID comparison
        if (pthread_equal(current->thread_id, tid)) {
            // Unlink the node
            if (prev == NULL) *head = current->next; // Removing Head
            else prev->next = current->next;         // Removing Middle/Tail

            free(current); // Release memory
            return;
        }
        prev = current;
        current = current->next;
    }
}

// Checks if a thread is already in the list.
// Used to prevent adding duplicates (Waiters) or to check Re-entrancy (Holders).
bool queue_stack_contains(TransactionNode *head, pthread_t tid) {
    TransactionNode *current = head;
    while (current != NULL) {
        if (pthread_equal(current->thread_id, tid)) return true;
        current = current->next;
    }
    return false;
}

#pragma endregion

#pragma region Core Lock Operations

LockStatus acquire_lock(EntityType type, LockMode request_mode) {
    pthread_t tid = pthread_self();

    // 1. Direct Access (O(1) Lookup)
    // We map the EntityType enum directly to an array index.
    int idx = (int) type;

    // Prevent crash if an invalid ID is passed.
    if (idx < 0 || idx >= TOTAL_TABLES) {
        printf("[FATAL] Invalid Table ID for Locking\n");
        return STATUS_ERROR;
    }

    // Create the lock structure for this table if it's the first time accessing it.
    if (lock_table[idx] == NULL) {
        lock_table[idx] = (LockNode *) calloc(1, sizeof(LockNode));
        lock_table[idx]->table_type = type;
        lock_table[idx]->current_mode = LOCK_FREE;
    }

    LockNode *lock = lock_table[idx];

    // 2. Check Compatibility
    // Can we grant the lock immediately?
    bool compatible = false;

    if (lock->current_mode == LOCK_FREE) {
        // Case A: Nobody has it.
        compatible = true;
    } else if (lock->current_mode == SHARED_LOCK && request_mode == SHARED_LOCK && lock->waiters_head == NULL) {
        // Case B: Shared (Read) Lock requested, existing holders are Readers, and no one is waiting.
        // (If waiters exist, we must queue to prevent starving the writer waiting in line).
        compatible = true;
    } else if (queue_stack_contains(lock->holders_head, tid)) {
        // Case C: Re-entrancy. I already hold this lock, so I can "re-acquire" it.
        compatible = true;
    }

    // 3. Grant Lock (Fast Path)
    if (compatible) {
        // Only add to holders list if not already there
        if (!queue_stack_contains(lock->holders_head, tid)) {
            // Add to Holders list. We pass NULL for tail because order doesn't matter for holders.
            queue_stack_push(&lock->holders_head, NULL, tid, request_mode);
        }
        lock->current_mode = request_mode;
        return STATUS_GRANTED;
    }

    // 4. Block and Wait (Slow Path)
    // Add myself to the Waiters Queue (FIFO).
    if (!queue_stack_contains(lock->waiters_head, tid)) {
        queue_stack_push(&lock->waiters_head, &lock->waiters_tail, tid, request_mode);
    }

    // Loop until the lock manager wakes us up by moving us to the holders list.
    while (true) {
        usleep(10000); // Sleep 10ms to save CPU
        if (queue_stack_contains(lock->holders_head, tid)) {
            return STATUS_GRANTED; // promoted to a holder
        }
    }
}

void release_lock(EntityType type) {
    pthread_t tid = pthread_self();

    // 1. Direct Access & Safety Check
    int idx = (int) type;
    if (idx < 0 || idx >= TOTAL_TABLES || lock_table[idx] == NULL) return;

    LockNode *lock = lock_table[idx];

    // 2. Remove Self from Holders
    // We are done with the resource, so remove our ID from the active holders list.
    queue_stack_remove(&lock->holders_head, tid);

    // If other threads (Example: other Readers) still hold the lock, we stop here.
    // We only wake up waiters if the resource is now completely free.
    if (lock->holders_head != NULL) return;

    // 3. Wake up next waiter
    // Resource is free. Check if anyone is waiting.
    lock->current_mode = LOCK_FREE;

    if (lock->waiters_head != NULL) {
        TransactionNode *next_txn = lock->waiters_head;

        // A. Pop the first waiter from the queue
        lock->waiters_head = next_txn->next;
        if (!lock->waiters_head) lock->waiters_tail = NULL; // Fix tail if queue empty

        // B. Promote them to Holder
        queue_stack_push(&lock->holders_head, NULL, next_txn->thread_id, next_txn->mode);
        lock->current_mode = next_txn->mode;

        // C. Reader cascade
        // If the new owner is a Reader, we should also wake up all other consecutive Readers waiting behind them.
        // This allows multiple readers to enter simultaneously (Shared Lock).
        if (next_txn->mode == SHARED_LOCK) {
            while (lock->waiters_head && lock->waiters_head->mode == SHARED_LOCK) {
                TransactionNode *reader = lock->waiters_head;

                // Pop Reader
                lock->waiters_head = reader->next;
                if (!lock->waiters_head) lock->waiters_tail = NULL;

                // Promote Reader
                queue_stack_push(&lock->holders_head, NULL, reader->thread_id, SHARED_LOCK);

                free(reader); // Free the waiter node (we created a new holder node)
            }
        }

        free(next_txn); // Free the original waiter node
    }
}

#pragma endregion

#pragma endregion


#pragma region Table Managers

#pragma region Tables Managers Declarations & Types

/* In C, you can't pass a function as a normal variable (like an int).
 * You have to use a "Function Pointer" (the address where the function lives in memory).
 * 'typedef' creates a new Data Type name for this complex syntax so we can use it easily late *
 * Type 1: The Writer Function
 * Meaning: "WriteFunc is a data type that stores the address of ANY function
 *           that accepts a File Pointer and a generic Data Pointer."
 * Syntax Breakdown:
 *   typedef void   -> The function must return nothing (void).
 *   (*WriteFunc)   -> The name of our new Type is WriteFunc. The (*) means it's a pointer.
 *   (FILE *fp, ...)-> The function must take these exact arguments.
 */
typedef void (*WriteFunc)(char *dest, void *data);

/* Type 2: The Parser Function
 * Meaning: "ParseFunc is a data type for functions that read a string and return a Struct."
 * Syntax Breakdown:
 *   typedef void * -> The function must return a generic pointer (to UserData, VehicleData, etc.)
 *   (*ParseFunc)   -> The name of our new Type.
 *   (char *line)   -> The function must take a single string argument.
 */
typedef void *(*ParseFunc)(char *line);

typedef bool (*CheckActiveFunc)(void *data);

// Sets the active status
typedef void (*SetActiveFunc)(void *data, bool status);

/* This struct bundles "Data" (filename) and "Behavior" (functions) together.
 * This allows us to write ONE generic function (like generic_save_to_storage) that works for any table.
 */
typedef struct {
    char filename[50];       // Example: "users.csv". Tells the system WHERE to save.
    char header[512];        // Example: "id,name...". Used if we need to create a new file or deal with different files.
    PrimaryIndexNode **index_table; // A pointer to the specific Hash Table (RAM Index) for this data. The Primary hash table.
    int row_size;            // Fixed Row Size for paging
    int page_size;         // Example: 2690 bytes
    int records_per_page;  // Fixed at 10

    /** BEHAVIOR FIELDS (Function Pointers)
     * Instead of storing data here, we store the INSTRUCTIONS on how to handle the data. */

    /** When we call tm->write_func(fp, data), the program follows this pointer
     * to run the specific function (example: user_writer) assigned to this manager. */
    WriteFunc write_func;

    /** When we call tm->parse_func(line), the program follows this pointer
     *  to run the specific logic (example: user_parser) to turn text into a struct. */
    ParseFunc parse_func;

    // A specific function to check if this specific struct is active
    CheckActiveFunc check_active;
    SetActiveFunc set_active;

} TableManager;

#pragma endregion

#pragma region Tables Managers Definition

// These structs connect the Data (File/Buffer) to the Behavior (Parser/Writer).
// They are the "Keys" required to call any function in the Execution Engine.

TableManager tm_company = {
        "../companies.csv",
        "id,name,building",
        company_index_table,
        ROW_SIZE_COMPANY,
        PAGE_SIZE_COMPANY,
        RECORDS_PER_PAGE,
        company_writer,
        company_parser,
        company_check_active,
        company_set_active

};

TableManager tm_user = {
        "../users.csv",
        "id,company_id,first_name,last_name,phone,email,is_student,is_employee,is_rizup,is_visitor",
        user_index_table,
        ROW_SIZE_USER,
        PAGE_SIZE_USER,
        RECORDS_PER_PAGE,
        user_writer,
        user_parser,
        user_check_active,
        user_set_active
};

TableManager tm_vehicle = {
        "../vehicles.csv",
        "id,user_id,make,model,color",
        vehicle_index_table,
        ROW_SIZE_VEHICLE,
        PAGE_SIZE_VEHICLE,
        RECORDS_PER_PAGE,
        vehicle_writer,
        vehicle_parser,
        vehicle_check_active,
        vehicle_set_active
};

TableManager tm_zone = {
        "../zones.csv",
        "id,name,loc,cap,rate,start,end,layout",
        zone_index_table,
        ROW_SIZE_ZONE,
        PAGE_SIZE_ZONE,
        RECORDS_PER_PAGE,
        zone_writer,
        zone_parser,
        zone_check_active,
        zone_set_active
};

TableManager tm_slot = {
        "../slots.csv",
        "id,zone,comp,user,row,col,num,status",
        slot_index_table,
        ROW_SIZE_SLOT,
        PAGE_SIZE_SLOT,
        RECORDS_PER_PAGE,
        slot_writer,
        slot_parser,
        slot_check_active,
        slot_set_active
};

TableManager tm_sensor = {
        "../sensors.csv",
        "id,slot,occupied,ping,bat,status",
        sensor_index_table,
        ROW_SIZE_SENSOR,
        PAGE_SIZE_SENSOR,
        RECORDS_PER_PAGE,
        sensor_writer,
        sensor_parser,
        sensor_check_active,
        sensor_set_active
};

TableManager tm_session = {
        "../sessions.csv",
        "id,user,plate,slot,start,end,fee,status",
        session_index_table,
        ROW_SIZE_SESSION,
        PAGE_SIZE_SESSION,
        RECORDS_PER_PAGE,
        session_writer,
        session_parser,
        session_check_active,
        session_set_active
};

TableManager tm_notif = {
        "../notifications.csv",
        "id,user,msg,time,type,read",
        notification_index_table,
        ROW_SIZE_NOTIFICATION,
        PAGE_SIZE_NOTIFICATION,
        RECORDS_PER_PAGE,
        notif_writer,
        notif_parser,
        notification_check_active,
        notification_set_active
};

#pragma endregion

#pragma endregion


#pragma region Storage Manager

// Reads a generic Page from disk into the provided memory buffer.
// Returns true if data was read, false if page was empty/new.
bool storage_read_page(TableManager *tm, int page_id, char *dest_buffer) {
    FILE *fp = fopen(tm->filename, "rb");
    if (!fp) {
        // File doesn't exist yet? Treat as a new empty page (All zeros).
        memset(dest_buffer, 0, tm->page_size);
        return false;
    }

    // Calculate Byte Offset
    long offset = (long) page_id * tm->page_size;

    // Jump to location
    if (fseek(fp, offset, SEEK_SET) != 0) {
        // Page likely doesn't exist (End of File). Return empty zeroed page.
        memset(dest_buffer, 0, tm->page_size);
        fclose(fp);
        return false;
    }

    // Read Data
    size_t bytes_read = fread(dest_buffer, 1, tm->page_size, fp);

    // If we read less than a full page (example: end of file), fill the rest with zeros
    if (bytes_read < tm->page_size) {
        memset(dest_buffer + bytes_read, 0, tm->page_size - bytes_read);
    }

    fclose(fp);
    return true;
}

// Writes a specific Page from memory to disk.
bool storage_write_page(TableManager *tm, int page_id, char *src_buffer) {
    // 1. Try Open in Read/Write mode (Preserves existing data)
    FILE *fp = fopen(tm->filename, "r+b");
    if (!fp) {
        // 2. File doesn't exist? Create it ("wb" mode)
        fp = fopen(tm->filename, "wb");
        if (!fp) return false; // Critical failure (Permissions?)
    }

    // Calculate Offset
    long offset = (long) page_id * tm->page_size;

    // Jump and Write
    // Note: If writing Page 5 to a new file, fseek automatically extends the file with zeros.
    fseek(fp, offset, SEEK_SET);
    size_t written = fwrite(src_buffer, 1, tm->page_size, fp);

    fclose(fp);

    // Return true only if we successfully wrote the full page
    return (written == tm->page_size);
}

// Helper: Returns total number of records currently on disk
// Used by Record Manager to determine the next available Line Number for Insert.
int disk_get_total_records(TableManager *tm) {
    FILE *fp = fopen(tm->filename, "rb");
    if (!fp) return 0;

    fseek(fp, 0, SEEK_END);
    long file_size = ftell(fp);
    fclose(fp);

    return (int) (file_size / tm->row_size);
}

// Function to physically remove deleted records from the file (hard delete)
void storage_hard_delete(TableManager *tm) {
    char temp_filename[100];
    // Create a temporary filename (example "users.csv.tmp")
    snprintf(temp_filename, sizeof(temp_filename), "%s.tmp", tm->filename);

    FILE *src = fopen(tm->filename, "rb"); // Open original file in Binary Read mode
    FILE *dst = fopen(temp_filename, "wb"); // Open temp file in Binary Write mode

    // Error Check: Did opening files fail?
    if (!src || !dst) {
        if (src) fclose(src); // Close source if it opened
        if (dst) {
            fclose(dst);          // Close dest if it opened
            remove(temp_filename); // Delete the empty temp file
        }
        return; // Exit, nothing to do
    }

    // Allocate memory to hold exactly one row
    char *row_buffer = (char *) malloc(tm->row_size);

    int kept = 0;     // Counter for active records
    int removed = 0;  // Counter for deleted records

    // Loop through the file, reading one row at a time
    while (fread(row_buffer, 1, tm->row_size, src) == tm->row_size) {

        bool is_active = false; // Assume deleted until proven active

        // Scan the last few bytes of the row for the Active Flag
        for (int i = tm->row_size - 5; i < tm->row_size - 1; i++) {
            // Check for sequence ",1" (Comma followed by 1)
            if (i >= 0 && row_buffer[i] == ',' && row_buffer[i + 1] == '1') {
                is_active = true; // Record is active
                break;
            }
        }

        // If the record is still active...
        if (is_active) {
            // Write it to the temporary file
            fwrite(row_buffer, 1, tm->row_size, dst);
            kept++;
        } else {
            // Otherwise, skip writing it (Hard Delete)
            removed++;
        }
    }

    free(row_buffer); // Release the memory buffer
    fclose(src);      // Close original file
    fclose(dst);      // Close temp file

    remove(tm->filename); // Delete the old file
    rename(temp_filename, tm->filename); // Rename temp file to original name

    // If we actually deleted something, print a log
    if (removed > 0) {
        printf("[COMPACT] %s: Pruned %d records. Kept %d.\n", tm->filename, removed, kept);
    }
}

#pragma endregion


#pragma region Buffer Manager

#pragma region Buffer

#define BUFFER_POOL_SIZE 5 // Max pages we can hold in RAM per table

// Represents one "Slot" in our Fixed Array that holds a Page
typedef struct {
    int page_id;   // The ID of the Page currently sitting here
    bool is_valid; // Is this slot actually holding data? (true/false)
    bool is_dirty; // Has the data been modified? (Needs saving?)
    unsigned long last_used_timestamp; // Timestamp: Used to decide which page to kick out when full
    char *raw_data; // Pointer to the actual memory block (Page Size)
} BufferFrame;

// Just the array of frames.
typedef struct {
    BufferFrame frames[BUFFER_POOL_SIZE];
} TableBuffer;

// We create one pool for each table directly.
TableBuffer company_buffer;
TableBuffer user_buffer;
TableBuffer vehicle_buffer;
TableBuffer zone_buffer;
TableBuffer slot_buffer;
TableBuffer sensor_buffer;
TableBuffer session_buffer;
TableBuffer notif_buffer;

#pragma endregion

#pragma region Buffer Functions

// Initializes a Buffer Pool by allocating memory and clearing all flags
void buffer_init(TableBuffer *tb, int page_size) {
    // 1. Safety Wipe: Zeros out the entire container to remove garbage values from RAM
    memset(tb, 0, sizeof(TableBuffer));

    // 2. Initialize Frames: Loop through every slot in our fixed-size pool
    for (int i = 0; i < BUFFER_POOL_SIZE; i++) {
        tb->frames[i].is_valid = false;  // Mark slot as Empty (contains no real data yet)
        tb->frames[i].is_dirty = false;  // Mark slot as Clean (no unsaved changes)
        tb->frames[i].page_id = -1;      // Set ID to -1 (No page is currently assigned)

        // 3. Allocate Heap Memory: Reserve the actual RAM block (Example: 2710 bytes) for this slot
        tb->frames[i].raw_data = (char *) calloc(1, page_size);
    }
}

// Maps a specific TableManager to its dedicated Buffer Pool in RAM.
// Since we have separate global buffers for each table, we need this helper to find the right one.
TableBuffer *get_buffer_for_table(TableManager *tm) {
    // Compare memory addresses to see which table we are working with
    if (tm == &tm_company) return &company_buffer;  // Is it the Company table? Return Company Buffer.
    if (tm == &tm_user) return &user_buffer;        // Is it the User table? Return User Buffer.
    if (tm == &tm_vehicle) return &vehicle_buffer;  // ... and so on.
    if (tm == &tm_zone) return &zone_buffer;
    if (tm == &tm_slot) return &slot_buffer;
    if (tm == &tm_sensor) return &sensor_buffer;
    if (tm == &tm_session) return &session_buffer;

    // Default fallback (should be Notification table if it reached here)
    return &notif_buffer;
}

// Requests a Page from RAM (The Buffer Manager)
// If the page is already in RAM, return it (Fast).
// If not, find a slot (evicting old data if needed), load from disk, and return it.
char *buffer_get_page(TableManager *tm, int page_id) {
    TableBuffer *tb = get_buffer_for_table(tm); // 1. Locate the correct RAM pool for this table
    unsigned long current_time = (unsigned long) clock(); // 2. Get current timestamp

    // 1: Check Buffer
    for (int i = 0; i < BUFFER_POOL_SIZE; i++) {
        // If slot acts as the page we want AND is valid...
        if (tb->frames[i].is_valid && tb->frames[i].page_id == page_id) {
            tb->frames[i].last_used_timestamp = current_time; // Update timestamp (Mark as recently used)
            return tb->frames[i].raw_data; // Return pointer to data
        }
    }

    // 2: Find a Slot
    int target_slot = -1;

    // A. Check for an empty slot first
    for (int i = 0; i < BUFFER_POOL_SIZE; i++) {
        if (!tb->frames[i].is_valid) {
            target_slot = i;
            break;
        }
    }

    // B. If full then find the oldest slot
    if (target_slot == -1) {
        unsigned long oldest = -1; // Max unsigned long value
        for (int i = 0; i < BUFFER_POOL_SIZE; i++) {
            if (tb->frames[i].last_used_timestamp < oldest) {
                oldest = tb->frames[i].last_used_timestamp;
                target_slot = i;
            }
        }

        // 3: Save dirty pages to disk
        // If the victim page was modified, we must save it to disk before wiping it.
        BufferFrame *victim = &tb->frames[target_slot];
        if (victim->is_dirty) {
            // Call Storage Manager.
            storage_write_page(tm, victim->page_id, victim->raw_data);
        }
    }

    // Prepare the slot
    BufferFrame *slot = &tb->frames[target_slot];
    slot->page_id = page_id; // Assign the new Page ID
    slot->is_valid = true; // Mark as occupied
    slot->is_dirty = false; // Freshly loaded pages are always clean
    slot->last_used_timestamp = current_time;

    // Call Storage Manager to read
    storage_read_page(tm, page_id, slot->raw_data);

    return slot->raw_data;
}

// Marks a page currently in RAM as "Dirty" (Modified).
// The Buffer Manager will know it must save this to disk before evicting it.
void buffer_mark_dirty(TableManager *tm, int page_id) {
    TableBuffer *tb = get_buffer_for_table(tm); // Get the specific RAM pool for this table

    // Loop through all slots (frames) in the buffer
    for (int i = 0; i < BUFFER_POOL_SIZE; i++) {
        // Find the slot that holds the Page we are looking for
        if (tb->frames[i].is_valid && tb->frames[i].page_id == page_id) {
            tb->frames[i].is_dirty = true; // Flag it as "Needs Saving" (Modified)
            return; // Found and marked, exit the function
        }
    }
}

// Loops through all frames and forces any dirty pages to disk immediately.
void buffer_flush_all(TableManager *tm) {
    TableBuffer *tb = get_buffer_for_table(tm); // Get the RAM pool for this table

    // Scan every slot in the buffer pool
    for (int i = 0; i < BUFFER_POOL_SIZE; i++) {
        // Check if the slot has data AND has unsaved changes (Dirty)
        if (tb->frames[i].is_valid && tb->frames[i].is_dirty) {

            // Attempt to write the data to the hard drive
            if (storage_write_page(tm, tb->frames[i].page_id, tb->frames[i].raw_data)) {
                tb->frames[i].is_dirty = false; // Success: Mark as "Clean" (Saved)
            } else {
                // Failure: Log error and keep "Dirty" flag true
                printf("[WARN] Failed to flush Page %d for %s. Data remains dirty in RAM.\n",
                       tb->frames[i].page_id, tm->filename);
            }
        }
    }
}

#pragma endregion

#pragma endregion


#pragma region Record Manager

void *record_get(TableManager *tm, char *search_id) {
    // 1. Ask Index: "Which line number is this ID?"
    int line_num = index_get_record_index(tm->index_table, search_id);
    if (line_num == -1) return NULL; // ID not found

    // 2. Math: Calculate Page and Slot
    int page_id = line_num / tm->records_per_page; // Example: 25 / 10 = Page 2
    int slot_id = line_num % tm->records_per_page; // Example: 25 % 10 = Slot 5

    // 3. Ask Buffer: "Get me this Page" (Reads from disk if needed)
    char *page_buffer = buffer_get_page(tm, page_id);
    if (!page_buffer) return NULL;

    // 4. Pointer Arithmetic: Find the specific row in RAM
    // Logic: Start of Page + (Slot Number * Size of One Row)
    char *record_location = page_buffer + (slot_id * tm->row_size);

    // 5. Parse
    void *obj = tm->parse_func(record_location);

    // 6. Check Active Status (Deleted or not)
    if (obj) {
        // We call the function pointer.
        // It jumps to 'user_check_active' (or company, etc) automatically.
        if (tm->check_active(obj) == false) {
            free(obj);   // Soft Deleted
            return NULL; // Pretend not found
        }
    }

    return obj;
}

bool record_insert(TableManager *tm, void *record_data, char *pk) {
    // 1. ask the Storage Helper for the count
    int line_num = disk_get_total_records(tm);

    // 2. Buffer Calc
    int page_id = line_num / tm->records_per_page;
    int slot_id = line_num % tm->records_per_page;

    // 3. Get Page
    // If this is a new page (example: Page 5 doesn't exist yet),
    // buffer_get_page calls disk_read_page which returns zeros. Perfect.
    char *page_buffer = buffer_get_page(tm, page_id);
    if (!page_buffer) return false;

    // 4. Write to buffer
    // We write the struct into a temporary string...
    char temp_buffer[330]; // big enough for the largest row
    tm->write_func(temp_buffer, record_data);

    // ...and copy it into the Page Buffer
    char *dest = page_buffer + (slot_id * tm->row_size);
    memcpy(dest, temp_buffer, tm->row_size);

    // 5. Mark Dirty
    // Tell Buffer Manager this page has changed
    buffer_mark_dirty(tm, page_id);

    // 6. Update Index
    index_insert_primary(tm->index_table, pk, line_num);

    buffer_flush_all(tm);
    return true;
}

bool record_update(TableManager *tm, char *pk, void *updated_data) {
    // 1. Find location
    int line_num = index_get_record_index(tm->index_table, pk);
    if (line_num == -1) return false;

    // 2. Calculate the address in buffer
    int page_id = line_num / tm->records_per_page;
    int slot_id = line_num % tm->records_per_page;

    // 3. Get the page from the buffer
    // This brings the data from disk to RAM if it isn't there already.
    char *page_buffer = buffer_get_page(tm, page_id);
    if (!page_buffer) return false;

    // 4. Write to RAM
    char *dest = page_buffer + (slot_id * tm->row_size);

    // We write directly to the buffer memory
    tm->write_func(dest, updated_data);

    // 5. Mark Dirty
    buffer_mark_dirty(tm, page_id);

    buffer_flush_all(tm);
    return true;
}

bool record_delete(TableManager *tm, char *pk) {
    // 1. Get data
    // record_get returns a pointer to a struct
    void *obj = record_get(tm, pk);
    if (!obj) return false; // Not found

    // 2. Mark unactive
    // We use the function pointer to set the flag safely
    tm->set_active(obj, false);

    // 3. save to disk
    // This serializes the modified object back to the Buffer/Disk
    bool success = record_update(tm, pk, obj);

    // 4. Clean up
    free(obj); // Important: record_get allocated this, we must free it.

    buffer_flush_all(tm);
    return success;
}

/* Reads all active records from the table and returns them as a list (Array)
 * Arguments:
 *   tm: The table manager
 *   out_count: A pointer to an integer where we will write the total number of items found
 * Returns:
 * A dynamically allocated array of pointers (void **). Must free this array later.
 * */
void **record_read_all(TableManager *tm, int *out_count) {

    // 1. Save changes to disk first
    // Ensure all data in RAM is saved to the file so we read the latest version.
    buffer_flush_all(tm);

    // 2. Get total number of rows
    // Ask the storage manager how many records are currently in the file.
    int total_lines = disk_get_total_records(tm);

    // If the file is empty, return nothing.
    if (total_lines == 0) {
        *out_count = 0;
        return NULL;
    }

    // 3. Prepare the list
    // Allocate enough memory to hold pointers to every possible record.
    void **results = (void **) malloc(total_lines * sizeof(void *));
    int count = 0;

    // 4. Loop through every record
    // We scan from line 0 to the end of the file.
    for (int i = 0; i < total_lines; i++) {

        // Calculate exactly where this record lives (Page # and Slot #).
        int page_id = i / tm->records_per_page;
        int slot_id = i % tm->records_per_page;

        // 5. Fetch Data from RAM
        // Ask the Buffer Manager for the page. It loads it from disk if needed.
        char *page_buffer = buffer_get_page(tm, page_id);
        if (!page_buffer) continue; // skip to the next iteration

        // 6. Find the specific row
        // Do pointer math to find the start of this specific record in the page.
        char *record_loc = page_buffer + (slot_id * tm->row_size);

        // 7. Parse raw bytes into a Struct
        // Convert the text data into a C object (User, Car, etc.).
        void *obj = tm->parse_func(record_loc);
        if (!obj) continue; // skip to the next iteration

        // 8. Filter deleted records
        // Only keep the record if it is marked "Active".
        if (tm->check_active(obj)) {
            results[count++] = obj; // Add to our results list
        } else {
            free(obj); // Throw away deleted records
        }
    }

    // 9. Return the final list
    *out_count = count; // Tell the caller how many we found
    return results;
}

/* Reads a record using a Line Number (from Secondary Index)
 * record_get works with IDs. This works with specific Line Numbers.
 * */
void *record_read_by_line(TableManager *tm, int line_num) {
    // 1. Calculate Page and Slot based on Line Number
    int page_id = line_num / tm->records_per_page; // Which Page?
    int slot_id = line_num % tm->records_per_page; // Which Slot inside that page?

    // 2. Fetch the Page from Buffer
    // If not in buffer, the Buffer Manager loads it from disk automatically.
    char *page_buffer = buffer_get_page(tm, page_id);
    if (!page_buffer) return NULL;

    // 3. Pointer Arithmetic to find the exact row
    // Start of Page + (Slot Number * Size of One Row)
    char *record_loc = page_buffer + (slot_id * tm->row_size);

    // 4. Parse the raw text into a C Struct and return it
    return tm->parse_func(record_loc);
}

#pragma endregion


#pragma region Logger

// Main Logging Function
void log_event(char *action, char *message) {
    // 1. Open Log File in Append Mode ("a")
    // This ensures we add to the end of the file, keeping history.
    FILE *fp = fopen("../system.log", "a");
    if (!fp) return;

    // 2. Get Context (Time & Who is doing it)
    time_t now = time(NULL);
    char *t_str = ctime(&now);

    // TRICK: ctime adds a '\n' at the end. We replace it with '\0' to keep the log on one line.
    t_str[strcspn(t_str, "\n")] = 0;

    // 3. Get Thread ID
    pthread_t tid = pthread_self();

    // 4. Write formatted line (No cast)
    fprintf(fp, "[%s] [TID:%lu] [%s] - %s\n",
            t_str, tid, action, message);

    fclose(fp);
}

#pragma endregion


#pragma region Execution Engine

#pragma region Companies

void exec_create_company(char *id, char *name, int building_number) {
    printf("\n[EXEC] REGISTER COMPANY %s\n", id);

    // 1. Lock
    if (acquire_lock(ENTITY_COMPANY, EXECUTE_LOCK) == STATUS_ERROR) return;

    // 2. Check Duplicate
    if (index_get_record_index(tm_company.index_table, id) != -1) {
        printf("[FAIL] Company ID %s already exists.\n", id);
        release_lock(ENTITY_COMPANY);
        return;
    }

    // 3. Prepare Data
    CompanyData c;
    strcpy(c.id, id);
    strcpy(c.company_name, name);
    c.building_number = building_number;
    c.is_active = true;

    // 4. Insert (Using Record Manager)
    if (record_insert(&tm_company, &c, id)) {
        printf("[SUCCESS] Company Registered.\n");
        log_event("COMPANIES", "CREATE");
    } else {
        printf("[FAIL] Storage Error.\n");
    }

    // 5. Unlock
    release_lock(ENTITY_COMPANY);
}

void exec_read_company(char *id) {
    printf("\n[EXEC] READ COMPANY %s\n", id);
    // 1. Lock
    if (acquire_lock(ENTITY_COMPANY, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Get (Using Record Manager)
    CompanyData *c = (CompanyData *) record_get(&tm_company, id);

    // 3. Print
    if (c) {
        printf("\n--- COMPANY DETAILS ---\n");
        printf("ID:       %s\n", c->id);
        printf("Name:     %s\n", c->company_name);
        printf("Building: %d\n", c->building_number);
        free(c); // record_get returns a copy/pointer we must free?
        // 'record_get' calls 'tm->parse_func' which does 'calloc'.
    } else {
        printf("[FAIL] Company %s not found.\n", id);
    }

    // 4. Unlock
    release_lock(ENTITY_COMPANY);
}

void exec_update_company_name(char *id, char *new_name) {
    printf("\n[EXEC] UPDATE COMPANY %s\n", id);
    // 1. Lock
    if (acquire_lock(ENTITY_COMPANY, EXECUTE_LOCK) == STATUS_ERROR) return;

    // 2. Get Old Data (RAM)
    CompanyData *c = (CompanyData *) record_get(&tm_company, id);
    if (c) {
        // 3. Update Memory
        strcpy(c->company_name, new_name);

        // 4. Commit to RAM (Mark Dirty)
        if (record_update(&tm_company, id, c)) {
            printf("[SUCCESS] Name updated to '%s'.\n", new_name);
            log_event("COMPANIES", "UPDATE");
        } else {
            printf("[FAIL] Update write error.\n");
        }
        free(c);
    } else {
        printf("[FAIL] Company not found.\n");
    }

    // 5. Unlock
    release_lock(ENTITY_COMPANY);
}

void exec_list_all_companies() {
    printf("\n[EXEC] COMPANY LIST\n");
    // 1. Lock
    if (acquire_lock(ENTITY_COMPANY, SHARED_LOCK) == STATUS_ERROR) return;

    int count = 0;
    // 2. Get Array of Pointers
    CompanyData **list = (CompanyData **) record_read_all(&tm_company, &count);

    // 3. Print
    if (list) {
        for (int i = 0; i < count; i++) {
            CompanyData *c = list[i];
            printf("[%s] %-20s (Bldg: %d)\n", c->id, c->company_name, c->building_number);
            free(c); // Free individual item
        }
        free(list); // Free the array
    } else {
        printf("(No companies found)\n");
    }

    // 4. Unlock
    release_lock(ENTITY_COMPANY);
}

void exec_delete_company(char *id) {
    printf("\n[EXEC] DELETE COMPANY %s (Deep Cascade)\n", id);

    // 1. Lock All Dependencies (Atomic Transaction)
    // We lock every table involved to prevent data inconsistency during this massive operation.
    if (acquire_lock(ENTITY_COMPANY, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_USER, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_VEHICLE, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_NOTIFICATION, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_SLOT, EXECUTE_LOCK) == STATUS_ERROR) return;

    // 2. Validate Existence
    if (index_get_record_index(tm_company.index_table, id) == -1) {
        printf("[FAIL] Company not found.\n");
        goto unlock_all;
    }

    // 3. Cascade A: Unassign Reserved Slots
    int count = 0;
    int *slots = index_get_secondary_results(fk_slot_company, id, &count);

    if (slots) {
        printf(" -> Unassigning %d reserved slots...\n", count);
        for (int i = 0; i < count; i++) {
            ParkingSlotData *s = (ParkingSlotData *) record_read_by_line(&tm_slot, slots[i]);
            if (s && s->is_active) {

                // 3a. Fix Index (Remove Company -> Slot mapping)
                index_remove_secondary(fk_slot_company, id, slots[i]);

                // 3b. Update Record (Set to Public/0)
                strcpy(s->assigned_company_id, "0");
                record_update(&tm_slot, s->id, s);

                free(s);
            }
        }
        free(slots);
    }

    // 4. Cascade B: Delete Employees and their Assets
    int u_count = 0;
    int *users = index_get_secondary_results(fk_user_company, id, &u_count);

    if (users) {
        printf(" -> Processing %d employees...\n", u_count);
        for (int i = 0; i < u_count; i++) {
            UserData *u = (UserData *) record_read_by_line(&tm_user, users[i]);
            if (u && u->is_active) {

                // 4a. Delete Employee Vehicles
                int v_count = 0;
                int *vehs = index_get_secondary_results(fk_vehicle_owner, u->id, &v_count);
                if (vehs) {
                    for (int j = 0; j < v_count; j++) {
                        VehicleData *v = (VehicleData *) record_read_by_line(&tm_vehicle, vehs[j]);
                        if (v) {
                            record_delete(&tm_vehicle, v->id);
                            free(v);
                        }
                    }
                    free(vehs);
                }

                // 4b. Delete Employee Notifications
                int n_count = 0;
                int *notifs = index_get_secondary_results(fk_notification_user, u->id, &n_count);
                if (notifs) {
                    for (int k = 0; k < n_count; k++) {
                        NotificationData *n = (NotificationData *) record_read_by_line(&tm_notif, notifs[k]);
                        if (n) {
                            record_delete(&tm_notif, n->id);
                            free(n);
                        }
                    }
                    free(notifs);
                }

                // 4c. Delete Employee Record
                record_delete(&tm_user, u->id);
                printf("    - Deleted Employee: %s\n", u->id);
                free(u);
            }
        }
        free(users);
    }

    // 5. Delete Company Record
    if (record_delete(&tm_company, id)) {
        printf("[SUCCESS] Company and all dependencies removed.\n");
        log_event("COMPANIES", "CASCADE_DELETE");
    } else {
        printf("[FAIL] Error deleting company record.\n");
    }

    // 6. Unlock All Resources
    unlock_all:
    release_lock(ENTITY_SLOT);
    release_lock(ENTITY_NOTIFICATION);
    release_lock(ENTITY_VEHICLE);
    release_lock(ENTITY_USER);
    release_lock(ENTITY_COMPANY);
}

#pragma endregion

#pragma region Users

void exec_create_user(char *id, char *company_id, char *fn, char *ln, char *email, char *phone,
                      bool is_stu, bool is_emp, bool is_riz, bool is_vis) {
    printf("\n[EXEC] REGISTER USER %s\n", id);

    // 1. Lock Resources
    // We need a Write Lock to create the user, and a Read Lock to verify the company exists.
    if (acquire_lock(ENTITY_USER, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_COMPANY, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Check Duplicate
    if (index_get_record_index(tm_user.index_table, id) != -1) {
        printf("[FAIL] User ID %s already exists.\n", id);
        release_lock(ENTITY_COMPANY);
        release_lock(ENTITY_USER);
        return;
    }

    // 3. Validate Foreign Key (Company)
    // If a company ID is provided (not "0"), ensure it actually exists in the system.
    if (strcmp(company_id, "0") != 0 && index_get_record_index(tm_company.index_table, company_id) == -1) {
        printf("[FAIL] Company %s does not exist.\n", company_id);
        release_lock(ENTITY_COMPANY);
        release_lock(ENTITY_USER);
        return;
    }

    // 4. Prepare Data
    UserData u;
    strcpy(u.id, id);
    strcpy(u.company_id, company_id);
    strcpy(u.first_name, fn);
    strcpy(u.last_name, ln);
    strcpy(u.email, email);
    strcpy(u.phone_number, phone);
    u.is_student = is_stu;
    u.is_employee = is_emp;
    u.is_rizup_member = is_riz;
    u.is_visitor = is_vis;
    u.is_active = true;

    // 5. Insert (Using Record Manager)
    if (record_insert(&tm_user, &u, id)) {
        printf("[SUCCESS] User %s registered.\n", id);

        // 6. Update Secondary Index (Company -> User Mapping)
        // If the user belongs to a company, map them so we can list "Employees by Company" later.
        int line = index_get_record_index(tm_user.index_table, id);
        if (strcmp(company_id, "0") != 0) {
            index_insert_secondary(fk_user_company, company_id, line);
        }
        log_event("USERS", "CREATE");
    } else {
        printf("[FAIL] Storage Write Error.\n");
    }

    // 7. Unlock Resources
    release_lock(ENTITY_COMPANY);
    release_lock(ENTITY_USER);
}

void exec_read_user(char *id) {
    // 1. Lock Resource (Shared Read)
    // We use a Shared Lock so multiple threads can view profiles simultaneously without blocking.
    if (acquire_lock(ENTITY_USER, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Fetch Record
    // Retrieve the user data from the Buffer Manager (or Disk if not cached).
    UserData *u = (UserData *) record_get(&tm_user, id);

    // 3. Display Profile
    if (u) {
        printf("\n--- USER PROFILE ---\n");
        printf("ID:      %s\n", u->id);
        printf("Name:    %s %s\n", u->first_name, u->last_name);
        printf("Email:   %s\n", u->email);
        printf("Company: %s\n", u->company_id);
        printf("Type:    %s\n", u->is_employee ? "Employee" : "Visitor/Student");

        // 4. Cleanup Memory
        // 'record_get' provides a fresh copy of the data; we must free it to avoid leaks.
        free(u);
    } else {
        printf("[FAIL] User %s not found.\n", id);
    }

    // 5. Release Lock
    release_lock(ENTITY_USER);
}

void exec_update_user_email(char *id, char *new_email) {
    printf("\n[EXEC] UPDATE EMAIL for %s\n", id);

    // 1. Lock Resource (Exclusive Write)
    // We need an Exclusive Lock because we are changing data, preventing others from reading inconsistent states.
    if (acquire_lock(ENTITY_USER, EXECUTE_LOCK) == STATUS_ERROR) return;

    // 2. Fetch Existing Record
    // Retrieve the current data from Buffer/Disk so we can modify it.
    UserData *u = (UserData *) record_get(&tm_user, id);

    if (u) {
        // 3. Modify Data in Memory
        // We update the struct field in our private memory copy.
        strcpy(u->email, new_email);

        // 4. Commit Changes to Storage
        // The Record Manager writes the updated struct back to the Buffer (and eventually Disk).
        if (record_update(&tm_user, id, u)) {
            printf("[SUCCESS] Email updated to %s.\n", new_email);
            log_event("USERS", "UPDATE_EMAIL");
        } else {
            printf("[FAIL] Update failed.\n");
        }

        // 5. Cleanup Memory
        free(u); // Free the temporary copy created by record_get
    } else {
        printf("[FAIL] User not found.\n");
    }

    // 6. Release Lock
    release_lock(ENTITY_USER);
}

void exec_delete_user(char *id) {
    printf("\n[EXEC] DELETE USER %s (Cascade)\n", id);

    // 1. Lock Dependencies (Atomic Transaction)
    // Lock all tables involved (User, Vehicle, Notification) to ensure the delete is safe.
    if (acquire_lock(ENTITY_USER, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_VEHICLE, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_NOTIFICATION, EXECUTE_LOCK) == STATUS_ERROR) return;

    // 2. Validate Existence
    if (index_get_record_index(tm_user.index_table, id) == -1) {
        printf("[FAIL] User not found.\n");
        goto unlock_user_all;
    }

    // 3. Cascade A: Delete User's Vehicles
    // Find all vehicles owned by this user and delete them first to maintain integrity.
    int v_count = 0;
    int *vehs = index_get_secondary_results(fk_vehicle_owner, id, &v_count);
    if (vehs) {
        printf(" -> Deleting %d vehicles owned by user...\n", v_count);
        for (int i = 0; i < v_count; i++) {
            VehicleData *v = (VehicleData *) record_read_by_line(&tm_vehicle, vehs[i]);
            if (v && v->is_active) {
                record_delete(&tm_vehicle, v->id);
                printf("    - Removed Vehicle: %s\n", v->id);
                free(v);
            }
        }
        free(vehs);
    }

    // 4. Cascade B: Delete User's Notifications
    // Remove any alerts or messages linked to this user ID.
    int n_count = 0;
    int *notifs = index_get_secondary_results(fk_notification_user, id, &n_count);
    if (notifs) {
        printf(" -> Deleting %d notifications...\n", n_count);
        for (int i = 0; i < n_count; i++) {
            NotificationData *n = (NotificationData *) record_read_by_line(&tm_notif, notifs[i]);
            if (n && n->is_active) {
                record_delete(&tm_notif, n->id);
                free(n);
            }
        }
        free(notifs);
    }

    // 5. Cascade C: Maintain Secondary Indexes (Company)
    // Crucial: If the user belongs to a company, we must manually remove them from the
    // "Company->User" index to prevent "Ghost Records" (index pointing to a deleted user).
    UserData *u_before_delete = (UserData *) record_get(&tm_user, id);
    if (u_before_delete) {
        if (strcmp(u_before_delete->company_id, "0") != 0) {
            int user_line = index_get_record_index(tm_user.index_table, id);
            if (user_line != -1) {
                index_remove_secondary(fk_user_company, u_before_delete->company_id, user_line);
            }
        }
        free(u_before_delete);
    }

    // 6. Perform Deletion (Soft Delete)
    if (record_delete(&tm_user, id)) {
        printf("[SUCCESS] User deleted.\n");
        log_event("USERS", "DELETE");
    } else {
        printf("[FAIL] Delete error.\n");
    }

    // 7. Unlock All Resources
    unlock_user_all:
    release_lock(ENTITY_NOTIFICATION);
    release_lock(ENTITY_VEHICLE);
    release_lock(ENTITY_USER);
}

void exec_list_all_users() {
    printf("\n--- ALL USERS ---\n");

    // 1. Lock Resource (Shared Read)
    // We use a Shared Lock to allow concurrent reading of the entire table.
    if (acquire_lock(ENTITY_USER, SHARED_LOCK) == STATUS_ERROR) return;

    int count = 0;
    // 2. Fetch All Records
    // Retrieves a dynamically allocated array containing pointers to every active user record.
    UserData **list = (UserData **) record_read_all(&tm_user, &count);

    // 3. Process and Display
    if (list) {
        for (int i = 0; i < count; i++) {
            UserData *u = list[i];
            printf("[%s] %-15s %-15s (Co: %s)\n", u->id, u->first_name, u->last_name, u->company_id);

            // 4. Cleanup Memory (Individual Items)
            // We must free every single struct we retrieved to prevent memory leaks.
            free(u);
        }
        // 5. Cleanup Memory (List Array)
        // Free the container array after we are done with the items.
        free(list);
    } else {
        printf("(No users found)\n");
    }

    // 6. Release Lock
    release_lock(ENTITY_USER);
}

void exec_get_users_by_company(char *comp_id) {
    printf("\n--- EMPLOYEES OF %s ---\n", comp_id);

    // 1. Lock Resource (Shared Read)
    // We use a Shared Lock to allow multiple threads to search the user table concurrently.
    if (acquire_lock(ENTITY_USER, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Query Secondary Index
    // Retrieve the list of line numbers for all users belonging to this Company ID.
    int count = 0;
    int *results = index_get_secondary_results(fk_user_company, comp_id, &count);

    if (results) {
        // 3. Iterate and Display Results
        for (int i = 0; i < count; i++) {
            // Fetch the actual user data using the line number from the index
            UserData *u = (UserData *) record_read_by_line(&tm_user, results[i]);

            if (u) {
                // Only list active employees (Skip soft-deleted ones)
                if (u->is_active) {
                    printf(" - %s %s (%s)\n", u->first_name, u->last_name, u->email);
                }
                free(u); // Free individual record memory
            }
        }
        free(results); // Free the array of line numbers
    } else {
        printf("(No employees found)\n");
    }

    // 4. Release Lock
    release_lock(ENTITY_USER);
}

void exec_update_user_company(char *user_id, char *new_company_id) {
    printf("\n[EXEC] UPDATE USER COMPANY for %s\n", user_id);

    // 1. Lock Resources
    // We need Write access to the User table and Read access to the Company table.
    if (acquire_lock(ENTITY_USER, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_COMPANY, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Fetch Existing Record
    UserData *u = (UserData *) record_get(&tm_user, user_id);

    if (u) {
        // 3. Update Data in Memory
        // CRITICAL: We must capture the OLD company ID before overwriting it
        // so we know which index bucket to clean up later.
        char old_company[ID_LEN];
        strcpy(old_company, u->company_id);

        strcpy(u->company_id, new_company_id);

        // 4. Commit Changes to Storage
        if (record_update(&tm_user, user_id, u)) {
            printf("[SUCCESS] User company updated.\n");

            // 5. Maintain Secondary Indexes
            // Update the "Company -> User" search index to prevent "Ghost Records".
            int user_line = index_get_record_index(tm_user.index_table, user_id);

            // 5a. Remove from Old Company Index (if they had one)
            if (strcmp(old_company, "0") != 0) {
                index_remove_secondary(fk_user_company, old_company, user_line);
            }

            // 5b. Add to New Company Index (if assigned)
            if (strcmp(new_company_id, "0") != 0) {
                index_insert_secondary(fk_user_company, new_company_id, user_line);
            }

            log_event("USERS", "UPDATE_COMPANY");
        }

        // 6. Cleanup Memory
        free(u);
    } else {
        printf("[FAIL] User not found.\n");
    }

    // 7. Release Locks
    release_lock(ENTITY_COMPANY);
    release_lock(ENTITY_USER);
}

#pragma endregion

#pragma region Vehicles

void exec_create_vehicle(char *plate, char *user_id, char *make, char *model, char *color) {
    printf("\n[EXEC] REGISTER VEHICLE %s\n", plate);

    // 1. Lock Resources
    // We need a Write Lock to create the vehicle, and a Read Lock to verify the owner exists.
    if (acquire_lock(ENTITY_VEHICLE, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_USER, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Check Duplicate
    if (index_get_record_index(tm_vehicle.index_table, plate) != -1) {
        printf("[FAIL] License Plate %s already exists.\n", plate);
        release_lock(ENTITY_USER);
        release_lock(ENTITY_VEHICLE);
        return;
    }

    // 3. Validate Foreign Key (Owner)
    if (index_get_record_index(tm_user.index_table, user_id) == -1) {
        printf("[FAIL] Owner (User %s) not found.\n", user_id);
        release_lock(ENTITY_USER);
        release_lock(ENTITY_VEHICLE);
        return;
    }

    // 4. Prepare Data
    VehicleData v;
    strcpy(v.id, plate);
    strcpy(v.user_id, user_id);
    strcpy(v.manufacturer, make);
    strcpy(v.model, model);
    strcpy(v.color, color);
    v.is_active = true;

    // 5. Insert (Using Record Manager)
    if (record_insert(&tm_vehicle, &v, plate)) {
        printf("[SUCCESS] Vehicle registered to %s.\n", user_id);

        // 6. Update Secondary Index (Owner -> Vehicle Mapping)
        // This allows us to quickly find all cars owned by this user later.
        int line = index_get_record_index(tm_vehicle.index_table, plate);
        index_insert_secondary(fk_vehicle_owner, user_id, line);

        log_event("VEHICLES", "CREATE");
    } else {
        printf("[FAIL] Storage Write Error.\n");
    }

    // 7. Unlock Resources
    release_lock(ENTITY_USER);
    release_lock(ENTITY_VEHICLE);
}

void exec_read_vehicle(char *plate) {
    // 1. Lock Resource (Shared Read)
    // We use a Shared Lock so multiple users can view this vehicle at the same time without blocking.
    if (acquire_lock(ENTITY_VEHICLE, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Fetch Record
    // The Record Manager checks the RAM Buffer first, then loads from Disk if needed.
    VehicleData *v = (VehicleData *) record_get(&tm_vehicle, plate);

    // 3. Display Details
    if (v) {
        printf("\n--- VEHICLE DETAILS ---\n");
        printf("Plate: %s\n", v->id);
        printf("Make:  %s %s\n", v->manufacturer, v->model);
        printf("Color: %s\n", v->color);
        printf("Owner: %s\n", v->user_id);

        // 4. Cleanup Memory
        // 'record_get' returns a dynamically allocated copy; we must free it to prevent leaks.
        free(v);
    } else {
        printf("[FAIL] Vehicle %s not found.\n", plate);
    }

    // 5. Release Lock
    release_lock(ENTITY_VEHICLE);
}

void exec_update_vehicle_color(char *plate, char *new_color) {
    printf("\n[EXEC] UPDATE VEHICLE %s\n", plate);

    // 1. Lock Resource (Exclusive Write)
    // We need an Exclusive Lock because we are modifying data, preventing others from reading inconsistent states.
    if (acquire_lock(ENTITY_VEHICLE, EXECUTE_LOCK) == STATUS_ERROR) return;

    // 2. Fetch Existing Record
    // Retrieve the current data from the Buffer/Disk to ensure we are updating the latest version.
    VehicleData *v = (VehicleData *) record_get(&tm_vehicle, plate);

    if (v) {
        // 3. Modify Data in Memory
        // We update the struct field in our private memory copy first.
        strcpy(v->color, new_color);

        // 4. Commit Changes to Storage
        // The Record Manager writes the updated struct back to the Buffer (and eventually Disk).
        if (record_update(&tm_vehicle, plate, v)) {
            printf("[SUCCESS] Color updated to %s.\n", new_color);
            log_event("VEHICLES", "UPDATE_COLOR");
        } else {
            printf("[FAIL] Update failed.\n");
        }

        // 5. Cleanup Memory
        free(v); // Free the temporary copy created by record_get
    } else {
        printf("[FAIL] Vehicle not found.\n");
    }

    // 6. Release Lock
    release_lock(ENTITY_VEHICLE);
}

void exec_delete_vehicle(char *plate) {
    printf("\n[EXEC] DELETE VEHICLE %s\n", plate);

    // 1. Lock Resource (Exclusive Write)
    // We need an Exclusive Lock to safely remove the record without other threads interfering.
    if (acquire_lock(ENTITY_VEHICLE, EXECUTE_LOCK) == STATUS_ERROR) return;

    // 2. Validate Existence
    // Check the Primary Index to see if this license plate actually exists in the system.
    if (index_get_record_index(tm_vehicle.index_table, plate) == -1) {
        printf("[FAIL] Vehicle not found.\n");
        release_lock(ENTITY_VEHICLE);
        return;
    }

    // 3. Perform Deletion (Soft Delete)
    // The Record Manager sets the 'is_active' flag to false, hiding it from views but keeping it for history.
    if (record_delete(&tm_vehicle, plate)) {
        printf("[SUCCESS] Vehicle deleted (History preserved).\n");
        log_event("VEHICLES", "DELETE");
    } else {
        printf("[FAIL] Delete error.\n");
    }

    // 4. Release Lock
    release_lock(ENTITY_VEHICLE);
}

void exec_list_all_vehicles() {
    printf("\n--- ALL VEHICLES ---\n");

    // 1. Lock Resource (Shared Read)
    // We use a Shared Lock to allow concurrent reading of the entire table.
    if (acquire_lock(ENTITY_VEHICLE, SHARED_LOCK) == STATUS_ERROR) return;

    int count = 0;
    // 2. Fetch All Records
    // Retrieves a dynamically allocated array containing pointers to every active vehicle record.
    VehicleData **list = (VehicleData **) record_read_all(&tm_vehicle, &count);

    // 3. Process and Display
    if (list) {
        for (int i = 0; i < count; i++) {
            VehicleData *v = list[i];
            printf("[%s] %-10s %-10s (Owner: %s)\n", v->id, v->manufacturer, v->model, v->user_id);

            // 4. Cleanup Memory (Individual Items)
            // We must free every single struct we retrieved to prevent memory leaks.
            free(v);
        }
        // 5. Cleanup Memory (List Array)
        // Free the container array after we are done with the items.
        free(list);
    } else {
        printf("(No vehicles found)\n");
    }

    // 6. Release Lock
    release_lock(ENTITY_VEHICLE);
}

void exec_get_vehicles_by_owner(char *user_id) {
    printf("\n--- VEHICLES FOR OWNER %s ---\n", user_id);

    // 1. Lock Resources (Shared Read)
    // We need shared access to both the Vehicle table (to search) and User table (to verify existence).
    if (acquire_lock(ENTITY_VEHICLE, SHARED_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_USER, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Validate User Existence
    // Ensure the "Owner" actually exists in the Primary Index before searching for their cars.
    if (index_get_record_index(tm_user.index_table, user_id) == -1) {
        printf("[FAIL] User not found.\n");
        release_lock(ENTITY_USER);
        release_lock(ENTITY_VEHICLE);
        return;
    }

    // 3. Query Secondary Index
    // Retrieve the list of line numbers for all vehicles linked to this User ID.
    int count = 0;
    int *results = index_get_secondary_results(fk_vehicle_owner, user_id, &count);

    if (results) {
        // 4. Iterate and Display Results
        for (int i = 0; i < count; i++) {
            // Fetch the actual vehicle data using the line number from the index
            VehicleData *v = (VehicleData *) record_read_by_line(&tm_vehicle, results[i]);

            if (v) {
                // Only show active records (Skip soft-deleted ones)
                if (v->is_active) {
                    printf(" - %s (%s %s, %s)\n", v->id, v->manufacturer, v->model, v->color);
                }
                free(v); // Free individual record memory
            }
        }
        free(results); // Free the array of line numbers
    } else {
        printf("(No vehicles registered)\n");
    }

    // 5. Release Locks
    release_lock(ENTITY_USER);
    release_lock(ENTITY_VEHICLE);
}

#pragma endregion

#pragma region Parking Zones

void exec_create_zone(char *id, char *name, char *loc, int cap, double rate, int start, int end, int layout) {
    printf("\n[EXEC] CREATE ZONE %s\n", id);

    // 1. Lock Resource (Exclusive Write)
    // We need an Exclusive Lock to safely add a new record to the table.
    if (acquire_lock(ENTITY_ZONE, EXECUTE_LOCK) == STATUS_ERROR) return;

    // 2. Check Duplicate
    // Ensure the Zone ID is unique by checking the Primary Index.
    if (index_get_record_index(tm_zone.index_table, id) != -1) {
        printf("[FAIL] Zone ID %s already exists.\n", id);
        release_lock(ENTITY_ZONE);
        return;
    }

    // 3. Prepare Data
    ParkingZoneData z;
    strcpy(z.id, id);
    strcpy(z.zone_name, name);
    strcpy(z.location, loc);
    z.capacity = cap;
    z.hourly_rate = rate;
    z.restricted_start_time = start;
    z.restricted_end_time = end;
    z.layout_type = (LayoutType) layout;
    z.is_active = true;

    // 4. Insert (Using Record Manager)
    // Writes the new struct to the Buffer (and eventually Disk) and updates the Primary Index.
    if (record_insert(&tm_zone, &z, id)) {
        printf("[SUCCESS] Zone '%s' created at %s.\n", name, loc);
        log_event("ZONES", "CREATE");
    } else {
        printf("[FAIL] Storage Write Error.\n");
    }

    // 5. Release Lock
    release_lock(ENTITY_ZONE);
}

void exec_read_zone(char *id) {
    // 1. Lock Resource (Shared Read)
    // We use a Shared Lock so multiple users can view zone details simultaneously.
    if (acquire_lock(ENTITY_ZONE, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Fetch Record
    // Retrieve the zone data from the Buffer Manager (or Disk if not cached).
    ParkingZoneData *z = (ParkingZoneData *) record_get(&tm_zone, id);

    // 3. Display Details
    if (z) {
        printf("\n--- ZONE DETAILS ---\n");
        printf("ID:       %s\n", z->id);
        printf("Name:     %s\n", z->zone_name);
        printf("Location: %s\n", z->location);
        printf("Capacity: %d\n", z->capacity);
        printf("Rate:     $%.2f/hr\n", z->hourly_rate);
        printf("Hours:    %04d - %04d\n", z->restricted_start_time, z->restricted_end_time);

        // 4. Cleanup Memory
        // 'record_get' returns a dynamically allocated copy; we must free it.
        free(z);
    } else {
        printf("[FAIL] Zone %s not found.\n", id);
    }

    // 5. Release Lock
    release_lock(ENTITY_ZONE);
}

void exec_update_zone_rules(char *id, double new_rate, int new_start, int new_end) {
    printf("\n[EXEC] UPDATE RULES for %s\n", id);

    // 1. Lock Resource (Exclusive Write)
    // We need an Exclusive Lock because we are modifying the zone's operational rules.
    if (acquire_lock(ENTITY_ZONE, EXECUTE_LOCK) == STATUS_ERROR) return;

    // 2. Fetch Existing Record
    // Retrieve the current zone data from the Buffer/Disk so we can edit it.
    ParkingZoneData *z = (ParkingZoneData *) record_get(&tm_zone, id);

    if (z) {
        // 3. Modify Data in Memory
        // Update the rate and time restrictions in our private struct copy.
        z->hourly_rate = new_rate;
        z->restricted_start_time = new_start;
        z->restricted_end_time = new_end;

        // 4. Commit Changes to Storage
        // The Record Manager writes the updated struct back to the Buffer (and eventually Disk).
        if (record_update(&tm_zone, id, z)) {
            printf("[SUCCESS] Rules updated ($%.2f/hr, %d-%d).\n", new_rate, new_start, new_end);
            log_event("ZONES", "UPDATE_RULES");
        } else {
            printf("[FAIL] Update failed.\n");
        }

        // 5. Cleanup Memory
        free(z); // Free the temporary copy created by record_get
    } else {
        printf("[FAIL] Zone not found.\n");
    }

    // 6. Release Lock
    release_lock(ENTITY_ZONE);
}

void exec_delete_zone(char *id) {
    printf("\n[EXEC] DELETE ZONE %s (Deep Cascade)\n", id);

    // 1. Lock Dependencies (Atomic Transaction)
    // We must lock the Zone, its Slots, and their Sensors to prevent data corruption during the cascade.
    if (acquire_lock(ENTITY_ZONE, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_SLOT, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_SENSOR, EXECUTE_LOCK) == STATUS_ERROR) return;

    // 2. Validate Existence
    // Ensure the Zone actually exists in the Primary Index before attempting to delete it.
    if (index_get_record_index(tm_zone.index_table, id) == -1) {
        printf("[FAIL] Zone not found.\n");
        goto unlock_zone_all;
    }

    // 3. Cascade A: Dismantle Slots
    // Retrieve all slots physically located within this zone.
    int s_count = 0;
    int *slots = index_get_secondary_results(fk_slot_zone, id, &s_count);

    if (slots) {
        printf(" -> Dismantling %d slots...\n", s_count);
        for (int i = 0; i < s_count; i++) {
            ParkingSlotData *s = (ParkingSlotData *) record_read_by_line(&tm_slot, slots[i]);
            if (s && s->is_active) {

                // 4. Sub-Cascade: Remove Sensors (Deep Delete)
                // Before deleting the slot, we must remove any IoT sensors attached to it.
                int sens_count = 0;
                int *sensors = index_get_secondary_results(fk_sensor_slot, s->id, &sens_count);
                if (sensors) {
                    for (int j = 0; j < sens_count; j++) {
                        SensorData *sens = (SensorData *) record_read_by_line(&tm_sensor, sensors[j]);
                        if (sens && sens->is_active) {
                            record_delete(&tm_sensor, sens->id);
                            free(sens);
                        }
                    }
                    free(sensors);
                }

                // 5. Delete Slot Record
                // Now that the sensors are gone, safe to remove the slot itself.
                record_delete(&tm_slot, s->id);
                printf("    - Removed Slot: %s\n", s->id);
                free(s);
            }
        }
        free(slots);
    }

    // 6. Delete Zone Record
    // Finally, remove the Zone record itself now that it is empty.
    if (record_delete(&tm_zone, id)) {
        printf("[SUCCESS] Zone dismantled.\n");
        log_event("ZONES", "CASCADE_DELETE");
    } else {
        printf("[FAIL] Delete error.\n");
    }

    // 7. Unlock All Resources
    unlock_zone_all:
    release_lock(ENTITY_SENSOR);
    release_lock(ENTITY_SLOT);
    release_lock(ENTITY_ZONE);
}

void exec_list_all_zones() {
    printf("\n--- PARKING ZONES ---\n");

    // 1. Lock Resource (Shared Read)
    // We use a Shared Lock to allow multiple users to list zones simultaneously without blocking.
    if (acquire_lock(ENTITY_ZONE, SHARED_LOCK) == STATUS_ERROR) return;

    int count = 0;
    // 2. Fetch All Records
    // Retrieves a dynamically allocated array containing pointers to every active zone record.
    ParkingZoneData **list = (ParkingZoneData **) record_read_all(&tm_zone, &count);

    // 3. Process and Display
    if (list) {
        for (int i = 0; i < count; i++) {
            ParkingZoneData *z = list[i];
            printf("[%s] %-15s (Cap: %d, Rate: $%.2f)\n",
                   z->id, z->zone_name, z->capacity, z->hourly_rate);

            // 4. Cleanup Memory (Individual Items)
            // We must free every single struct we retrieved to prevent memory leaks.
            free(z);
        }
        // 5. Cleanup Memory (List Array)
        // Free the container array after we are done with the items.
        free(list);
    } else {
        printf("(No zones found)\n");
    }

    // 6. Release Lock
    release_lock(ENTITY_ZONE);
}

#pragma endregion

#pragma region Parking Slots

void exec_create_slot(char *id, char *zone_id, char *row, int col, int num, int status) {
    printf("\n[EXEC] REGISTER SLOT %s\n", id);

    // 1. Lock Resources
    // We need a Write Lock to create the slot, and a Read Lock to verify the zone exists.
    if (acquire_lock(ENTITY_SLOT, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_ZONE, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Check Duplicate
    if (index_get_record_index(tm_slot.index_table, id) != -1) {
        printf("[FAIL] Slot ID %s already exists.\n", id);
        release_lock(ENTITY_ZONE);
        release_lock(ENTITY_SLOT);
        return;
    }

    // 3. Validate Foreign Key (Zone)
    if (index_get_record_index(tm_zone.index_table, zone_id) == -1) {
        printf("[FAIL] Zone %s not found.\n", zone_id);
        release_lock(ENTITY_ZONE);
        release_lock(ENTITY_SLOT);
        return;
    }

    // 4. Prepare Data
    ParkingSlotData s;
    strcpy(s.id, id);
    strcpy(s.zone_id, zone_id);
    s.row = row[0];
    s.column = col;
    s.number = num;
    s.status = (SlotStatus) status;
    strcpy(s.assigned_company_id, "0"); // Default: Public
    strcpy(s.assigned_user_id, "0");    // Default: Public
    s.is_active = true;

    // 5. Insert (Using Record Manager)
    if (record_insert(&tm_slot, &s, id)) {
        printf("[SUCCESS] Slot registered in Zone %s.\n", zone_id);

        // 6. Update Secondary Index (Zone -> Slot Mapping)
        // Link the new slot to its zone so we can list "Slots in Zone X" later.
        int line = index_get_record_index(tm_slot.index_table, id);
        index_insert_secondary(fk_slot_zone, zone_id, line);

        log_event("SLOTS", "CREATE");
    } else {
        printf("[FAIL] Storage Write Error.\n");
    }

    // 7. Unlock Resources
    release_lock(ENTITY_ZONE);
    release_lock(ENTITY_SLOT);
}

void exec_read_slot(char *id) {
    // 1. Lock Resource (Shared Read)
    // We use a Shared Lock so multiple users can check slot status simultaneously.
    if (acquire_lock(ENTITY_SLOT, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Fetch Record
    // Retrieve the slot data from the Buffer Manager (or Disk if not cached).
    ParkingSlotData *s = (ParkingSlotData *) record_get(&tm_slot, id);

    // 3. Display Details
    if (s) {
        printf("\n--- SLOT DETAILS ---\n");
        printf("ID:       %s\n", s->id);
        printf("Zone:     %s\n", s->zone_id);
        printf("Location: Row %c, Col %d\n", s->row, s->column);
        printf("Status:   %s\n", (s->status == SLOT_OCCUPIED) ? "OCCUPIED" :
                                 (s->status == SLOT_MAINTENANCE) ? "MAINTENANCE" : "AVAILABLE");

        // Show reservation info if applicable
        if (strcmp(s->assigned_company_id, "0") != 0)
            printf("Reserved: Company %s\n", s->assigned_company_id);

        // 4. Cleanup Memory
        // We must free the struct copy returned by record_get to prevent leaks.
        free(s);
    } else {
        printf("[FAIL] Slot %s not found.\n", id);
    }

    // 5. Release Lock
    release_lock(ENTITY_SLOT);
}

void exec_assign_slot_company(char *slot_id, char *company_id) {
    printf("\n[EXEC] RESERVE SLOT %s for %s\n", slot_id, company_id);

    // 1. Lock Resources
    // We need Write access to the Slot (to modify ownership) and Read access to Company (to verify existence).
    if (acquire_lock(ENTITY_SLOT, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_COMPANY, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Validate Foreign Key (Company)
    // Ensure the Company ID actually exists before assigning a slot to it.
    if (index_get_record_index(tm_company.index_table, company_id) == -1) {
        printf("[FAIL] Company not found.\n");
        release_lock(ENTITY_COMPANY);
        release_lock(ENTITY_SLOT);
        return;
    }

    // 3. Fetch Existing Record
    ParkingSlotData *s = (ParkingSlotData *) record_get(&tm_slot, slot_id);

    if (s) {
        // 4. Capture Old State
        // Crucial: We must know who previously owned the slot to clean up the secondary index correctly.
        char old_company_id[ID_LEN];
        strcpy(old_company_id, s->assigned_company_id);

        // 5. Update Data in Memory
        strcpy(s->assigned_company_id, company_id);
        strcpy(s->assigned_user_id, "0"); // Reset user when company takes over

        // 6. Commit Changes to Storage
        // The Record Manager writes the updated struct back to the Buffer (and eventually Disk).
        if (record_update(&tm_slot, slot_id, s)) {
            printf("[SUCCESS] Slot reserved.\n");

            // 7. Maintain Secondary Indexes
            // Update the "Company -> Slot" search index to prevent "Ghost Records".
            int line = index_get_record_index(tm_slot.index_table, slot_id);

            // 7a. Remove Old Mapping (if it wasn't Public/0)
            if (strcmp(old_company_id, "0") != 0) {
                index_remove_secondary(fk_slot_company, old_company_id, line);
            }

            // 7b. Add New Mapping
            index_insert_secondary(fk_slot_company, company_id, line);

            log_event("SLOTS", "ASSIGN_COMPANY");
        }

        // 8. Cleanup Memory
        free(s); // Free the temporary copy created by record_get
    } else {
        printf("[FAIL] Slot not found.\n");
    }

    // 9. Release Locks
    release_lock(ENTITY_COMPANY);
    release_lock(ENTITY_SLOT);
}

void exec_delete_slot(char *id) {
    printf("\n[EXEC] DELETE SLOT %s (Cascade)\n", id);

    // 1. Lock Dependencies (Atomic Transaction)
    // We must lock both the Slot table and the Sensor table to prevent data inconsistency during the cascade.
    if (acquire_lock(ENTITY_SLOT, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_SENSOR, EXECUTE_LOCK) == STATUS_ERROR) return;

    // 2. Validate Existence
    // Ensure the Slot actually exists in the Primary Index before attempting to delete it.
    if (index_get_record_index(tm_slot.index_table, id) == -1) {
        printf("[FAIL] Slot not found.\n");
        goto unlock_slot_all;
    }

    // 3. Cascade: Remove Attached Sensors
    // Find all IoT sensors physically attached to this slot and remove them first.
    int count = 0;
    int *sensors = index_get_secondary_results(fk_sensor_slot, id, &count);

    if (sensors) {
        printf(" -> Removing %d sensors...\n", count);
        for (int i = 0; i < count; i++) {
            SensorData *sens = (SensorData *) record_read_by_line(&tm_sensor, sensors[i]);
            if (sens && sens->is_active) {
                // Delete the sensor record (Soft Delete)
                record_delete(&tm_sensor, sens->id);
                free(sens);
            }
        }
        free(sensors); // Free the array of line numbers
    }

    // 4. Delete Slot Record
    // Now that dependencies are gone, safe to remove the slot itself.
    if (record_delete(&tm_slot, id)) {
        printf("[SUCCESS] Slot deleted.\n");
        log_event("SLOTS", "DELETE");
    } else {
        printf("[FAIL] Delete error.\n");
    }

    // 5. Unlock All Resources
    unlock_slot_all:
    release_lock(ENTITY_SENSOR);
    release_lock(ENTITY_SLOT);
}

void exec_list_slots_in_zone(char *zone_id) {
    printf("\n--- SLOTS IN ZONE %s ---\n", zone_id);

    // 1. Lock Resources (Shared Read)
    // We need shared access to the Zone table (to verify existence) and the Slot table (to search).
    if (acquire_lock(ENTITY_SLOT, SHARED_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_ZONE, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Validate Zone Existence
    // Ensure the Zone actually exists in the Primary Index before searching for its slots.
    if (index_get_record_index(tm_zone.index_table, zone_id) == -1) {
        printf("[FAIL] Zone not found.\n");
        release_lock(ENTITY_ZONE);
        release_lock(ENTITY_SLOT);
        return;
    }

    // 3. Query Secondary Index
    // Retrieve the list of line numbers for all slots physically located in this Zone.
    int count = 0;
    int *results = index_get_secondary_results(fk_slot_zone, zone_id, &count);

    if (results) {
        // 4. Iterate and Display Results
        for (int i = 0; i < count; i++) {
            // Fetch the actual slot data using the line number from the index
            ParkingSlotData *s = (ParkingSlotData *) record_read_by_line(&tm_slot, results[i]);

            if (s) {
                // Only list active slots (Skip soft-deleted ones)
                if (s->is_active) {
                    char *st = (s->status == SLOT_OCCUPIED) ? "[BUSY]" : "[FREE]";
                    printf(" - %s (%c-%d) %s\n", s->id, s->row, s->number, st);
                }
                free(s); // Free individual record memory
            }
        }
        free(results); // Free the array of line numbers
    } else {
        printf("(No slots defined)\n");
    }

    // 5. Release Locks
    release_lock(ENTITY_ZONE);
    release_lock(ENTITY_SLOT);
}

#pragma endregion

#pragma region Sensors

void exec_create_sensor(char *id, char *slot_id, int bat, int status) {
    printf("\n[EXEC] REGISTER SENSOR %s\n", id);

    // 1. Lock Resources
    // We need a Write Lock to create the sensor, and a Read Lock to verify the slot exists.
    if (acquire_lock(ENTITY_SENSOR, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_SLOT, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Check Duplicate
    if (index_get_record_index(tm_sensor.index_table, id) != -1) {
        printf("[FAIL] Sensor ID %s already exists.\n", id);
        release_lock(ENTITY_SLOT);
        release_lock(ENTITY_SENSOR);
        return;
    }

    // 3. Validate Foreign Key (Slot)
    // Ensure the Slot ID actually exists before attaching a sensor to it.
    if (index_get_record_index(tm_slot.index_table, slot_id) == -1) {
        printf("[FAIL] Slot %s not found.\n", slot_id);
        release_lock(ENTITY_SLOT);
        release_lock(ENTITY_SENSOR);
        return;
    }

    // 4. Prepare Data
    SensorData s;
    strcpy(s.id, id);
    strcpy(s.slot_id, slot_id);
    s.battery_level = bat;
    s.status = (SensorStatus) status;
    s.is_occupied = false;
    s.last_ping = time(NULL);
    s.is_active = true;

    // 5. Insert (Using Record Manager)
    if (record_insert(&tm_sensor, &s, id)) {
        printf("[SUCCESS] Sensor attached to Slot %s.\n", slot_id);

        // 6. Update Secondary Index (Slot -> Sensor Mapping)
        // Link the new sensor to its slot so we can identify "Sensors on Slot X".
        int line = index_get_record_index(tm_sensor.index_table, id);
        index_insert_secondary(fk_sensor_slot, slot_id, line);

        log_event("SENSORS", "CREATE");
    } else {
        printf("[FAIL] Storage Write Error.\n");
    }

    // 7. Unlock Resources
    release_lock(ENTITY_SLOT);
    release_lock(ENTITY_SENSOR);
}

void exec_read_sensor(char *id) {
    // 1. Lock Resource (Shared Read)
    // We use a Shared Lock so multiple users can check sensor status simultaneously.
    if (acquire_lock(ENTITY_SENSOR, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Fetch Record
    // Retrieve the sensor data from the Buffer Manager (or Disk if not cached).
    SensorData *s = (SensorData *) record_get(&tm_sensor, id);

    // 3. Display Details
    if (s) {
        printf("\n--- SENSOR STATUS ---\n");
        printf("ID:       %s\n", s->id);
        printf("Slot:     %s\n", s->slot_id);
        printf("Reading:  %s\n", s->is_occupied ? "OCCUPIED" : "FREE");
        printf("Battery:  %d%%\n", s->battery_level);
        printf("Status:   %s\n", (s->status == SENSOR_ACTIVE) ? "ACTIVE" : "OFFLINE");

        // 4. Cleanup Memory
        // We must free the struct copy returned by record_get to prevent leaks.
        free(s);
    } else {
        printf("[FAIL] Sensor %s not found.\n", id);
    }

    // 5. Release Lock
    release_lock(ENTITY_SENSOR);
}

void exec_update_sensor_signal(char *id, bool is_occupied) {
    printf("\n[EXEC] SENSOR SIGNAL %s -> %s\n", id, is_occupied ? "OCCUPIED" : "FREE");

    // 1. Lock Resource (Exclusive Write)
    // We need an Exclusive Lock because we are updating the sensor's real-time status.
    if (acquire_lock(ENTITY_SENSOR, EXECUTE_LOCK) == STATUS_ERROR) return;

    // 2. Fetch Existing Record
    // Retrieve the current sensor data from Buffer/Disk.
    SensorData *s = (SensorData *) record_get(&tm_sensor, id);

    if (s) {
        // 3. Process Signal in Memory
        // Update the occupancy flag, timestamp, and simulate battery drain.
        s->is_occupied = is_occupied;
        s->last_ping = time(NULL);
        if (s->battery_level > 0) s->battery_level--;

        // 4. Commit Changes to Storage
        // The Record Manager writes the updated struct back to the Buffer (and eventually Disk).
        if (record_update(&tm_sensor, id, s)) {
            printf("[SUCCESS] Signal processed. Battery: %d%%\n", s->battery_level);
            log_event("SENSORS", "SIGNAL_UPDATE");
        } else {
            printf("[FAIL] Update failed.\n");
        }

        // 5. Cleanup Memory
        free(s); // Free the temporary copy created by record_get
    } else {
        printf("[FAIL] Sensor not found.\n");
    }

    // 6. Release Lock
    release_lock(ENTITY_SENSOR);
}

void exec_delete_sensor(char *id) {
    printf("\n[EXEC] DELETE SENSOR %s\n", id);

    // 1. Lock Resource (Exclusive Write)
    // We need an Exclusive Lock to safely remove the record without other threads interfering.
    if (acquire_lock(ENTITY_SENSOR, EXECUTE_LOCK) == STATUS_ERROR) return;

    // 2. Validate Existence
    // Check the Primary Index to ensure this sensor ID actually exists before attempting deletion.
    if (index_get_record_index(tm_sensor.index_table, id) == -1) {
        printf("[FAIL] Sensor not found.\n");
        release_lock(ENTITY_SENSOR);
        return;
    }

    // 3. Perform Deletion (Soft Delete)
    // The Record Manager sets the 'is_active' flag to false, hiding it from views while preserving history.
    if (record_delete(&tm_sensor, id)) {
        printf("[SUCCESS] Sensor removed.\n");
        log_event("SENSORS", "DELETE");
    } else {
        printf("[FAIL] Delete error.\n");
    }

    // 4. Release Lock
    release_lock(ENTITY_SENSOR);
}

void exec_list_all_sensors() {
    printf("\n--- IOT SENSOR NETWORK ---\n");

    // 1. Lock Resource (Shared Read)
    // We use a Shared Lock to allow multiple admins to monitor the network simultaneously.
    if (acquire_lock(ENTITY_SENSOR, SHARED_LOCK) == STATUS_ERROR) return;

    int count = 0;
    // 2. Fetch All Records
    // Retrieves a dynamically allocated array containing pointers to every active sensor record.
    SensorData **list = (SensorData **) record_read_all(&tm_sensor, &count);

    // 3. Process and Display
    if (list) {
        for (int i = 0; i < count; i++) {
            SensorData *s = list[i];
            printf("[%s] Slot: %-10s | %-8s | Bat: %d%%\n",
                   s->id, s->slot_id, s->is_occupied ? "BUSY" : "FREE", s->battery_level);

            // 4. Cleanup Memory (Individual Items)
            // We must free every single struct we retrieved to prevent memory leaks.
            free(s);
        }
        // 5. Cleanup Memory (List Array)
        // Free the container array after we are done with the items.
        free(list);
    } else {
        printf("(No sensors found)\n");
    }

    // 6. Release Lock
    release_lock(ENTITY_SENSOR);
}

void exec_get_sensors_by_slot(char *slot_id) {
    printf("\n--- SENSORS FOR SLOT %s ---\n", slot_id);

    // 1. Lock Resources (Shared Read)
    // We need shared access to the Slot table (to verify existence) and the Sensor table (to search).
    if (acquire_lock(ENTITY_SENSOR, SHARED_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_SLOT, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Validate Slot Existence
    // Ensure the Slot ID actually exists in the Primary Index before searching for attached sensors.
    if (index_get_record_index(tm_slot.index_table, slot_id) == -1) {
        printf("[FAIL] Slot not found.\n");
        release_lock(ENTITY_SLOT);
        release_lock(ENTITY_SENSOR);
        return;
    }

    // 3. Query Secondary Index
    // Retrieve the list of line numbers for all sensors attached to this specific Slot ID.
    int count = 0;
    int *results = index_get_secondary_results(fk_sensor_slot, slot_id, &count);

    if (results) {
        // 4. Iterate and Display Results
        for (int i = 0; i < count; i++) {
            // Fetch the actual sensor data using the line number from the index
            SensorData *s = (SensorData *) record_read_by_line(&tm_sensor, results[i]);

            if (s) {
                // Only list active sensors (Skip soft-deleted ones)
                if (s->is_active) {
                    printf(" - %s (Signal: %s)\n", s->id, s->is_occupied ? "OCCUPIED" : "FREE");
                }
                free(s); // Free individual record memory
            }
        }
        free(results); // Free the array of line numbers
    } else {
        printf("(No sensors attached)\n");
    }

    // 5. Release Locks
    release_lock(ENTITY_SLOT);
    release_lock(ENTITY_SENSOR);
}

#pragma endregion

#pragma region Parking Sessions (Transactions)

void exec_parking_entry(char *user_id, char *plate, char *slot_id) {
    printf("\n[TXN] ENTRY REQUEST: %s (User: %s) @ Slot %s\n", plate, user_id, slot_id);

    // 1. Lock Resources (Transactional Integrity)
    // We need Write locks for entities we modify (Session, Slot) and Shared locks for validation (User, Vehicle).
    if (acquire_lock(ENTITY_SESSION, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_SLOT, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_USER, SHARED_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_VEHICLE, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Validate Existence
    // Check Primary Indexes to ensure the User and Vehicle actually exist.
    if (index_get_record_index(tm_user.index_table, user_id) == -1) {
        printf("[FAIL] User %s not found.\n", user_id);
        goto unlock_entry;
    }
    if (index_get_record_index(tm_vehicle.index_table, plate) == -1) {
        printf("[FAIL] Vehicle %s not found.\n", plate);
        goto unlock_entry;
    }

    // 3. Validate Slot Availability
    // Retrieve the slot to ensure it is valid and physically empty (Status: AVAILABLE).
    ParkingSlotData *slot = (ParkingSlotData *) record_get(&tm_slot, slot_id);
    if (!slot) {
        printf("[FAIL] Slot %s does not exist.\n", slot_id);
        goto unlock_entry;
    }
    if (slot->status != SLOT_AVAILABLE) {
        printf("[FAIL] Slot is currently %s (Not Available).\n",
               slot->status == SLOT_OCCUPIED ? "OCCUPIED" : "MAINTENANCE");
        free(slot);
        goto unlock_entry;
    }

    // 4. Business Logic: Check Double Parking
    // Scan the secondary index for this vehicle's history to ensure it isn't currently active (Status: SESSION_ACTIVE).
    int count = 0;
    int *history = index_get_secondary_results(fk_session_vehicle, plate, &count);
    bool is_already_parked = false;

    if (history) {
        for (int i = 0; i < count; i++) {
            ParkingSessionData *s = (ParkingSessionData *) record_read_by_line(&tm_session, history[i]);
            if (s && s->status == SESSION_ACTIVE) {
                is_already_parked = true;
                printf("[FAIL] Vehicle %s is already parked (Session %s).\n", plate, s->id);
                free(s);
                break;
            }
            if (s) free(s);
        }
        free(history);
    }

    if (is_already_parked) {
        free(slot);
        goto unlock_entry;
    }

    // 5. Update Slot State (Occupancy)

    // A. Capture the previous user ID (usually "0") to clean up indexes later.
    char old_user[ID_LEN];
    strcpy(old_user, slot->assigned_user_id);

    // B. Modify Data in Memory
    slot->status = SLOT_OCCUPIED;
    strcpy(slot->assigned_user_id, user_id);

    // C. Commit Slot Update
    record_update(&tm_slot, slot_id, slot);

    // D. Maintain Secondary Index (User -> Slot)
    // If the slot is not permanently reserved by a company, map it to the current driver.
    if (strcmp(slot->assigned_company_id, "0") == 0) {
        int slot_line = index_get_record_index(tm_slot.index_table, slot_id);
        index_remove_secondary(fk_slot_user, old_user, slot_line);
        index_insert_secondary(fk_slot_user, user_id, slot_line);
    } else {
        printf("[INFO] Slot is company-reserved. Keeping company assignment.\n");
    }

    free(slot);

    // 6. Denormalization (Data Caching)
    // Fetch the user's name to store it statically in the session (preserves history even if user changes name later).
    UserData *u = (UserData *) record_get(&tm_user, user_id);
    char u_name[50] = "Unknown";
    if (u) {
        strcpy(u_name, u->first_name);
        free(u);
    }

    // 7. Create Session Record
    // Generate a unique Session ID and populate entry details.
    ParkingSessionData sess;
    sprintf(sess.id, "SES-%ld", time(NULL));
    strcpy(sess.user_id, user_id);
    strcpy(sess.vehicle_plate, plate);
    strcpy(sess.slot_id, slot_id);
    strcpy(sess.cached_user_name, u_name);
    sess.start_time = time(NULL);
    sess.end_time = 0;
    sess.total_fee = 0.0;
    sess.status = SESSION_ACTIVE;
    sess.is_active = true;

    // 8. Commit Session and Update Indexes
    // Insert the session record and update THREE secondary indexes for fast history lookups.
    if (record_insert(&tm_session, &sess, sess.id)) {
        printf("[SUCCESS] Gate Open. Session %s started.\n", sess.id);

        int line = index_get_record_index(tm_session.index_table, sess.id);
        index_insert_secondary(fk_session_user, user_id, line);
        index_insert_secondary(fk_session_vehicle, plate, line);
        index_insert_secondary(fk_session_slot, slot_id, line);

        log_event("SESSIONS", "ENTRY");
    } else {
        printf("[FAIL] Storage Error.\n");
    }

    // 9. Unlock All Resources
    unlock_entry:
    release_lock(ENTITY_VEHICLE);
    release_lock(ENTITY_USER);
    release_lock(ENTITY_SLOT);
    release_lock(ENTITY_SESSION);
}

void exec_parking_exit(char *plate) {
    printf("\n[TXN] EXIT REQUEST: %s\n", plate);

    // 1. Lock Resources (Transactional Integrity)
    // We need Write locks to close the session and free the slot, and a Read lock to check pricing.
    if (acquire_lock(ENTITY_SESSION, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_SLOT, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_ZONE, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Retrieve Active Session
    // We scan the vehicle's history to find the currently open session (Status: ACTIVE).
    ParkingSessionData *active_sess = NULL;
    int count = 0;
    int *history = index_get_secondary_results(fk_session_vehicle, plate, &count);

    if (history) {
        for (int i = 0; i < count; i++) {
            ParkingSessionData *s = (ParkingSessionData *) record_read_by_line(&tm_session, history[i]);
            if (s) {
                if (s->status == SESSION_ACTIVE) {
                    active_sess = s;
                    break; // Found it
                }
                free(s);
            }
        }
        free(history);
    }

    // 3. Validate Data Integrity
    // Ensure we found a valid session and that the linked slot record still exists.
    if (!active_sess) {
        printf("[FAIL] No active session found for vehicle %s.\n", plate);
        goto unlock_exit;
    }

    ParkingSlotData *slot = (ParkingSlotData *) record_get(&tm_slot, active_sess->slot_id);
    if (!slot) {
        printf("[FAIL] Data Integrity Error: Slot %s not found.\n", active_sess->slot_id);
        free(active_sess);
        goto unlock_exit;
    }

    // 4. Calculate Fee
    // Fetch the hourly rate from the Zone configuration and compute the cost based on duration.
    double hourly_rate = 5.0;
    ParkingZoneData *zone = (ParkingZoneData *) record_get(&tm_zone, slot->zone_id);
    if (zone) {
        hourly_rate = zone->hourly_rate;
        free(zone);
    }

    time_t now = time(NULL);
    double hours = difftime(now, active_sess->start_time) / 3600.0;
    if (hours < 0.01) hours = 0.01; // Minimum charge threshold
    double fee = hours * hourly_rate;

    printf(" -> Duration: %.2f hrs | Rate: $%.2f/hr\n", hours, hourly_rate);

    // 5. Close Session
    // Timestamp the exit, record the fee, and mark the session as COMPLETED.
    active_sess->end_time = now;
    active_sess->total_fee = fee;
    active_sess->status = SESSION_COMPLETED;

    record_update(&tm_session, active_sess->id, active_sess);

    // 6. Free the Slot
    // Mark the parking slot as AVAILABLE so new cars can enter.
    slot->status = SLOT_AVAILABLE;

    // 7. Maintain Secondary Index (User -> Slot)
    // If this was a public slot, we must remove the temporary User assignment to keep the index clean.
    if (strcmp(slot->assigned_company_id, "0") == 0) {
        // A. Capture Old User
        char old_user[ID_LEN];
        strcpy(old_user, slot->assigned_user_id);

        // B. Clear User in Memory
        strcpy(slot->assigned_user_id, "0");

        // C. Update Index (Remove User -> Slot mapping)
        int slot_line = index_get_record_index(tm_slot.index_table, slot->id);
        index_remove_secondary(fk_slot_user, old_user, slot_line);
        index_insert_secondary(fk_slot_user, "0", slot_line);
    }

    record_update(&tm_slot, slot->id, slot);

    printf("[SUCCESS] Payment: $%.2f. Barrier Open. Goodbye!\n", fee);
    log_event("SESSIONS", "EXIT");

    // 8. Cleanup and Unlock
    free(active_sess);
    free(slot);

    unlock_exit:
    release_lock(ENTITY_ZONE);
    release_lock(ENTITY_SLOT);
    release_lock(ENTITY_SESSION);
}

void exec_read_session(char *id) {
    // 1. Lock Resource (Shared Read)
    // We use a Shared Lock so multiple users can view session history concurrently.
    if (acquire_lock(ENTITY_SESSION, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Fetch Record
    // Retrieve the session data from the Buffer Manager (or Disk if not cached).
    ParkingSessionData *s = (ParkingSessionData *) record_get(&tm_session, id);

    // 3. Display Details
    if (s) {
        printf("\n--- SESSION DETAILS ---\n");
        printf("ID:    %s\n", s->id);
        printf("Plate: %s\n", s->vehicle_plate);
        printf("Slot:  %s\n", s->slot_id);
        printf("State: %s\n", s->status == SESSION_ACTIVE ? "ACTIVE" : "COMPLETED");

        if (s->status == SESSION_COMPLETED) {
            printf("Fee:   $%.2f\n", s->total_fee);
        }

        // 4. Cleanup Memory
        // 'record_get' returns a dynamically allocated copy; we must free it to prevent leaks.
        free(s);
    } else {
        printf("[FAIL] Session %s not found.\n", id);
    }

    // 5. Release Lock
    release_lock(ENTITY_SESSION);
}

void exec_get_session_history(char *plate) {
    printf("\n--- HISTORY FOR %s ---\n", plate);

    // 1. Lock Resource (Shared Read)
    // We use a Shared Lock so multiple users can query history simultaneously without blocking entries/exits.
    if (acquire_lock(ENTITY_SESSION, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Query Secondary Index (Vehicle -> Sessions)
    // Retrieve the list of line numbers for all parking sessions associated with this license plate.
    int count = 0;
    int *results = index_get_secondary_results(fk_session_vehicle, plate, &count);

    if (results) {
        printf("%-15s | %-15s | %-10s | %-8s | %-8s\n", "Session ID", "Driver Name", "Slot", "Status", "Fee");
        printf("----------------------------------------------------------------------\n");

        // 3. Iterate and Display Results
        for (int i = 0; i < count; i++) {
            // 4. Fetch Record
            // Retrieve the session data using the line number from the index.
            ParkingSessionData *s = (ParkingSessionData *) record_read_by_line(&tm_session, results[i]);

            if (s) {
                // Note: We access 'cached_user_name' here, which was denormalized at entry time
                // to preserve the name even if the user profile changes later.
                char *st = (s->status == SESSION_ACTIVE) ? "ACTIVE" : "DONE";
                printf("%-15s | %-15s | %-10s | %-8s | $%.2f\n",
                       s->id, s->cached_user_name, s->slot_id, st, s->total_fee);

                // 5. Cleanup Memory (Individual Items)
                free(s);
            }
        }
        // 6. Cleanup Memory (Index Result Array)
        free(results);
    } else {
        printf("(No history found)\n");
    }

    // 7. Release Lock
    release_lock(ENTITY_SESSION);
}

#pragma endregion

#pragma region Notifications

void exec_send_notification(char *user_id, char *message, int type) {
    printf("\n[EXEC] NOTIFY %s\n", user_id);

    // 1. Lock Resources
    // We need Write access to the Notification table and Read access to the User table (for validation).
    if (acquire_lock(ENTITY_NOTIFICATION, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_USER, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Validate User Existence
    // Ensure the recipient User ID actually exists in the Primary Index.
    if (index_get_record_index(tm_user.index_table, user_id) == -1) {
        printf("[FAIL] User %s not found. Cannot send message.\n", user_id);
        release_lock(ENTITY_USER);
        release_lock(ENTITY_NOTIFICATION);
        return;
    }

    // 3. Generate ID
    // Create a unique identifier based on the current timestamp.
    char id[ID_LEN];
    sprintf(id, "MSG-%ld", time(NULL));

    // 4. Prepare Data
    NotificationData n;
    strcpy(n.id, id);
    strcpy(n.user_id, user_id);
    strcpy(n.message, message);
    n.type = (NotificationType) type;
    n.sent_time = time(NULL);
    n.is_read = false;
    n.is_active = true;

    // 5. Insert Record
    // Write the notification to the Buffer/Disk.
    if (record_insert(&tm_notif, &n, id)) {
        printf("[SUCCESS] Notification sent to %s.\n", user_id);

        // 6. Update Secondary Index (User -> Notifications)
        // Link the new message to the user so we can display their "Inbox" later.
        int line = index_get_record_index(tm_notif.index_table, id);
        index_insert_secondary(fk_notification_user, user_id, line);

        log_event("NOTIFICATIONS", "SEND");
    } else {
        printf("[FAIL] Storage Write Error.\n");
    }

    // 7. Release Locks
    release_lock(ENTITY_USER);
    release_lock(ENTITY_NOTIFICATION);
}

void exec_read_notification(char *id) {
    // 1. Lock Resource (Shared Read)
    // We use a Shared Lock so multiple users can read their messages simultaneously.
    if (acquire_lock(ENTITY_NOTIFICATION, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Fetch Record
    // Retrieve the notification data from the Buffer Manager (or Disk if not cached).
    NotificationData *n = (NotificationData *) record_get(&tm_notif, id);

    // 3. Display Details
    if (n) {
        printf("\n--- MESSAGE DETAILS ---\n");
        printf("ID:       %s\n", n->id);
        printf("To:       %s\n", n->user_id);
        printf("Sent:     %ld (Unix Time)\n", n->sent_time);
        printf("Status:   %s\n", n->is_read ? "READ" : "UNREAD");
        printf("Type:     %s\n", (n->type == NOTIF_ALERT) ? "ALERT" :
                                 (n->type == NOTIF_WARNING) ? "WARNING" : "RECEIPT");
        printf("Body:     %s\n", n->message);

        // 4. Cleanup Memory
        // We must free the struct copy returned by record_get to prevent leaks.
        free(n);
    } else {
        printf("[FAIL] Notification %s not found.\n", id);
    }

    // 5. Release Lock
    release_lock(ENTITY_NOTIFICATION);
}

void exec_mark_notification_read(char *id) {
    printf("\n[EXEC] MARK READ %s\n", id);

    // 1. Lock Resource (Exclusive Write)
    // We need an Exclusive Lock because we are modifying the 'is_read' status bit.
    if (acquire_lock(ENTITY_NOTIFICATION, EXECUTE_LOCK) == STATUS_ERROR) return;

    // 2. Fetch Existing Record
    // Retrieve the current notification data from Buffer/Disk.
    NotificationData *n = (NotificationData *) record_get(&tm_notif, id);

    if (n) {
        // 3. Check Current State
        if (n->is_read) {
            printf("[INFO] Already marked as read.\n");
        } else {
            // 4. Update Status in Memory
            n->is_read = true;

            // 5. Commit Changes to Storage
            // The Record Manager writes the updated struct back to the Buffer (and eventually Disk).
            if (record_update(&tm_notif, id, n)) {
                printf("[SUCCESS] Message marked as read.\n");
                log_event("NOTIFICATIONS", "MARK_READ");
            } else {
                printf("[FAIL] Update failed.\n");
            }
        }

        // 6. Cleanup Memory
        free(n); // Free the temporary copy created by record_get
    } else {
        printf("[FAIL] Notification not found.\n");
    }

    // 7. Release Lock
    release_lock(ENTITY_NOTIFICATION);
}

void exec_delete_notification(char *id) {
    printf("\n[EXEC] DELETE NOTIFICATION %s\n", id);

    // 1. Lock Resource (Exclusive Write)
    // We need an Exclusive Lock to safely remove the record without other threads interfering.
    if (acquire_lock(ENTITY_NOTIFICATION, EXECUTE_LOCK) == STATUS_ERROR) return;

    // 2. Validate Existence
    // Check the Primary Index to ensure this notification ID actually exists before attempting deletion.
    if (index_get_record_index(tm_notif.index_table, id) == -1) {
        printf("[FAIL] Notification not found.\n");
        release_lock(ENTITY_NOTIFICATION);
        return;
    }

    // 3. Perform Deletion (Soft Delete)
    // The Record Manager sets the 'is_active' flag to false, hiding it from views while preserving history.
    if (record_delete(&tm_notif, id)) {
        printf("[SUCCESS] Message deleted.\n");
        log_event("NOTIFICATIONS", "DELETE");
    } else {
        printf("[FAIL] Delete error.\n");
    }

    // 4. Release Lock
    release_lock(ENTITY_NOTIFICATION);
}

void exec_get_user_inbox(char *user_id) {
    printf("\n--- INBOX FOR %s ---\n", user_id);

    // 1. Lock Resources (Shared Read)
    // We need shared access to the User table (validation) and Notification table (retrieval).
    if (acquire_lock(ENTITY_NOTIFICATION, SHARED_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_USER, SHARED_LOCK) == STATUS_ERROR) return;

    // 2. Validate User Existence
    // Ensure the User ID actually exists in the Primary Index before searching for their messages.
    if (index_get_record_index(tm_user.index_table, user_id) == -1) {
        printf("[FAIL] User not found.\n");
        release_lock(ENTITY_USER);
        release_lock(ENTITY_NOTIFICATION);
        return;
    }

    // 3. Query Secondary Index (User -> Notifications)
    // Retrieve the list of line numbers for all notifications sent to this specific User ID.
    int count = 0;
    int *results = index_get_secondary_results(fk_notification_user, user_id, &count);

    if (results) {
        printf("%-15s | %-8s | %-30s\n", "ID", "Status", "Message Snippet");
        printf("----------------------------------------------------------\n");

        // 4. Iterate and Display Results
        for (int i = 0; i < count; i++) {
            // Fetch the actual notification data using the line number from the index
            NotificationData *n = (NotificationData *) record_read_by_line(&tm_notif, results[i]);

            if (n) {
                // Only list active messages (Skip soft-deleted ones)
                if (n->is_active) {
                    // Create a short preview (snippet) of the message for the list view
                    char snippet[30];
                    strncpy(snippet, n->message, 25);
                    snippet[25] = '\0';
                    if (strlen(n->message) > 25) strcat(snippet, "...");

                    printf("%-15s | %-8s | %s\n", n->id, n->is_read ? "READ" : "NEW", snippet);
                }

                // 5. Cleanup Memory (Individual Items)
                free(n);
            }
        }
        // 6. Cleanup Memory (Index Result Array)
        free(results);
    } else {
        printf("(Inbox is empty)\n");
    }

    // 7. Release Locks
    release_lock(ENTITY_USER);
    release_lock(ENTITY_NOTIFICATION);
}

#pragma endregion

#pragma endregion


#pragma region System Start & Shutdown

#pragma region Index Rebuild

void generic_rebuild_index(TableManager *tm) {
    int total = disk_get_total_records(tm);
    char id_buffer[ID_LEN];
    char raw_line[512]; // Temp buffer for raw parsing

    for (int i = 0; i < total; i++) {
        // 1. Read Raw Line (Using Buffer Manager for speed)
        int page_id = i / tm->records_per_page;
        int slot_id = i % tm->records_per_page;
        char *page_buffer = buffer_get_page(tm, page_id);
        if (!page_buffer) continue;

        char *record_loc = page_buffer + (slot_id * tm->row_size);

        // 2. Check if Active (Skip deleted records)
        // We use the specific parser to get the object, check it, then free it.
        void *obj = tm->parse_func(record_loc);
        if (obj) {
            if (tm->check_active(obj)) {
                // 3. Extract ID (All structs have ID as the first string)
                // We can safely cast to CompanyData* just to access the first member 'id'
                // because all structs start with 'char id[ID_LEN]'.
                strcpy(id_buffer, ((CompanyData *) obj)->id);

                // 4. Insert into Index
                index_insert_primary(tm->index_table, id_buffer, i);
            }
            free(obj);
        }
    }
}

void generic_rebuild_secondary_index(TableManager *tm, SecondaryIndexNode **index,
                                     void (*extractor)(char *line, char *buffer)) {
    // 1. Initialize Loop
    // Get the total number of physical slots used in the file to define scan range.
    int total = disk_get_total_records(tm);
    char fk_buffer[ID_LEN] = {0};

    // 2. Scan Every Record (Linear Scan)
    for (int i = 0; i < total; i++) {
        // 3. Calculate Location
        // Map the linear line number (i) to a physical Page ID and Slot Offset.
        int page_id = i / tm->records_per_page;
        int slot_id = i % tm->records_per_page;

        // 4. Access Buffer Manager
        // Retrieve the page from memory (or load from disk if missing).
        char *page_buffer = buffer_get_page(tm, page_id);
        if (!page_buffer) continue;

        // 5. Compute Memory Address
        // Find exactly where this record starts within the page buffer.
        char *record_loc = page_buffer + (slot_id * tm->row_size);

        // 6. Parse Raw Bytes
        // Convert the binary data into a usable struct so we can check its status flags.
        void *obj = tm->parse_func(record_loc);
        if (obj) {
            // 7. Filter Active Records
            // Ignore soft-deleted records; we don't want them cluttering the search index.
            if (tm->check_active(obj)) {

                // 8. Extract Key
                // Use the provided callback function to pull the specific Foreign Key (example: user_id) directly from the raw data.
                extractor(record_loc, fk_buffer);

                // 9. Insert into Index
                // Map the extracted Foreign Key to the current Line Number (i).
                index_insert_secondary(index, fk_buffer, i);
            }

            // 10. Cleanup Memory
            free(obj);
        }
    }
}

#pragma endregion

void initialize_system() {
    printf("=== [INIT] Booting ParkFlow Engine... ===\n");

    // 1. Initialize Buffers
    buffer_init(&company_buffer, PAGE_SIZE_COMPANY);
    buffer_init(&user_buffer, PAGE_SIZE_USER);
    buffer_init(&vehicle_buffer, PAGE_SIZE_VEHICLE);
    buffer_init(&zone_buffer, PAGE_SIZE_ZONE);
    buffer_init(&slot_buffer, PAGE_SIZE_SLOT);
    buffer_init(&sensor_buffer, PAGE_SIZE_SENSOR);
    buffer_init(&session_buffer, PAGE_SIZE_SESSION);
    buffer_init(&notif_buffer, PAGE_SIZE_NOTIFICATION);
    printf("=== [INIT] Memory Buffers Ready. ===\n");

    // 2. Rebuild Primary Indexes (
    printf("=== [INIT] Rebuilding Primary Indexes... ===\n");
    generic_rebuild_index(&tm_company);
    generic_rebuild_index(&tm_user);
    generic_rebuild_index(&tm_vehicle);
    generic_rebuild_index(&tm_zone);
    generic_rebuild_index(&tm_slot);
    generic_rebuild_index(&tm_sensor);
    generic_rebuild_index(&tm_session);
    generic_rebuild_index(&tm_notif);

    // 3. Rebuild Secondary Indexes
    printf("=== [INIT] Rebuilding Secondary Indexes... ===\n");

    // User -> Company
    generic_rebuild_secondary_index(&tm_user, fk_user_company, extract_user_company_fk);

    // Vehicle -> Owner
    generic_rebuild_secondary_index(&tm_vehicle, fk_vehicle_owner, extract_vehicle_user_fk);

    // Slot Relations
    generic_rebuild_secondary_index(&tm_slot, fk_slot_zone, extract_slot_zone_fk);
    generic_rebuild_secondary_index(&tm_slot, fk_slot_company, extract_slot_company_fk);
    generic_rebuild_secondary_index(&tm_slot, fk_slot_user, extract_slot_user_fk);

    // Sensor -> Slot
    generic_rebuild_secondary_index(&tm_sensor, fk_sensor_slot, extract_sensor_slot_fk);

    // Session Relations
    generic_rebuild_secondary_index(&tm_session, fk_session_vehicle, extract_session_vehicle_fk);
    generic_rebuild_secondary_index(&tm_session, fk_session_slot, extract_session_slot_fk);
    generic_rebuild_secondary_index(&tm_session, fk_session_user, extract_session_user_fk);

    // Notification -> User
    generic_rebuild_secondary_index(&tm_notif, fk_notification_user, extract_notif_user_fk);

    printf("=== [INIT] System Ready. ===\n\n");
}

void perform_shutdown() {
    printf("[SHUTDOWN] Compacting Database Files...\n");

    buffer_flush_all(&tm_company);
    buffer_flush_all(&tm_user);
    buffer_flush_all(&tm_vehicle);
    buffer_flush_all(&tm_zone);
    buffer_flush_all(&tm_slot);
    buffer_flush_all(&tm_sensor);
    buffer_flush_all(&tm_session);
    buffer_flush_all(&tm_notif);

    // compact files to remove holes from deletions
    storage_hard_delete(&tm_company);
    storage_hard_delete(&tm_user);
    storage_hard_delete(&tm_vehicle);
    storage_hard_delete(&tm_zone);
    storage_hard_delete(&tm_slot);
    storage_hard_delete(&tm_sensor);
    storage_hard_delete(&tm_session);
    storage_hard_delete(&tm_notif);
    printf("[SHUTDOWN] Data Secured. Goodbye.\n");
}

#pragma endregion


#pragma region Tests

void test_data() {
    printf("\n>>>  PLANTING KING HUSSEIN BUSINESS PARK DATA...\n");

    exec_create_company("C-MSFT", "Microsoft Jordan", 15);
    exec_create_company("C-ZAIN", "Zain ZINC", 23);
    exec_create_company("C-ORCL", "Oracle Systems", 4);
    exec_create_company("C-HTU", "Al-Hussein Tech Univ", 10);
    exec_create_company("C-BANK", "Bank al Etihad", 7);

    exec_create_zone("Z-01", "Gate 2 & 3 Main", "Southeast Gates", 150, 0.0, 600, 1800, LAYOUT_GRID);
    exec_create_zone("Z-02", "Gate 3 Visitor", "Gate 3 Side", 40, 1.50, 600, 2100, LAYOUT_LINEAR);
    exec_create_zone("Z-03A", "Gate 4 Staff", "Western Edge", 80, 0.0, 600, 1800, LAYOUT_LINEAR);
    exec_create_zone("Z-03B", "Gate 4 Student", "Western Edge", 100, 1.50, 600, 2200, LAYOUT_LINEAR);
    exec_create_zone("Z-04", "Rizup Gym Parking", "Central Bldg", 50, 0.0, 0, 2400, LAYOUT_GARAGE);
    exec_create_zone("Z-05A", "Perimeter Streets", "North-South Rds", 30, 0.0, 0, 2400, LAYOUT_LINEAR);
    exec_create_zone("Z-05B", "Central Square", "Mid Park", 25, 0.0, 0, 2400, LAYOUT_GRID);
    exec_create_zone("Z-06-UG1", "Undrgrnd B17-19", "Bldgs 17-18-19", 60, 0.0, 0, 2400, LAYOUT_GARAGE);
    exec_create_zone("Z-06-UG2", "Undrgrnd B15-16", "Bldgs 15-16", 40, 0.0, 0, 2400, LAYOUT_GARAGE);
    exec_create_zone("Z-06-UG3", "Undrgrnd B30", "Bldg 30", 20, 0.0, 0, 2400, LAYOUT_GARAGE);
    exec_create_zone("Z-07", "Gate 5 & 6", "North Area", 120, 0.0, 0, 2400, LAYOUT_GRID);

    exec_create_user("U-MSFT-01", "C-MSFT", "Rami", "Ahmed", "r.ahmed@msft.com", "079-001", 0, 1, 0, 0);
    exec_create_user("U-HTU-01", "C-HTU", "Sara", "Khalil", "s.khalil@htu.edu.jo", "079-002", 1, 0, 0, 0);
    exec_create_user("U-MGR-01", "C-ORCL", "Omar", "Zaid", "o.zaid@oracle.com", "079-003", 0, 1, 0, 0);
    exec_create_user("U-GYM-01", "0", "Dana", "Gym", "d.gym@gmail.com", "079-004", 0, 0, 1, 0);
    exec_create_user("U-VIS-01", "0", "John", "Doe", "j.doe@visitor.com", "079-005", 0, 0, 0, 1);
    exec_create_user("U-MSFT-02", "C-MSFT", "Laila", "Nasser", "l.nasser@msft.com", "079-020", 0, 1, 0, 0);
    exec_create_user("U-MSFT-03", "C-MSFT", "Karim", "Salameh", "k.salameh@msft.com", "079-021", 0, 1, 0, 0);
    exec_create_user("U-MSFT-04", "C-MSFT", "Hana", "Diab", "h.diab@msft.com", "079-022", 0, 1, 0, 0);
    exec_create_user("U-MSFT-05", "C-MSFT", "Fadi", "Bishara", "f.bishara@msft.com", "079-023", 0, 1, 0, 0);
    exec_create_user("U-MSFT-06", "C-MSFT", "Nour", "Awad", "n.awad@msft.com", "079-024", 0, 1, 0, 0);
    exec_create_user("U-HTU-02", "C-HTU", "Yazeed", "Mansour", "y.mansour@htu.edu.jo", "079-025", 1, 0, 0, 0);
    exec_create_user("U-HTU-03", "C-HTU", "Rania", "Khoury", "r.khoury@htu.edu.jo", "079-026", 1, 0, 0, 0);
    exec_create_user("U-HTU-04", "C-HTU", "Tariq", "Haddad", "t.haddad@htu.edu.jo", "079-027", 1, 0, 0, 0);
    exec_create_user("U-HTU-05", "C-HTU", "Layla", "Suleiman", "l.suleiman@htu.edu.jo", "079-028", 1, 0, 0, 0);
    exec_create_user("U-HTU-06", "C-HTU", "Ziad", "Rahhal", "z.rahhal@htu.edu.jo", "079-029", 1, 0, 0, 0);
    exec_create_user("U-ORCL-02", "C-ORCL", "Samir", "Ghanem", "s.ghanem@oracle.com", "079-030", 0, 1, 0, 0);
    exec_create_user("U-ORCL-03", "C-ORCL", "Muna", "Zaki", "m.zaki@oracle.com", "079-031", 0, 1, 0, 0);
    exec_create_user("U-ORCL-04", "C-ORCL", "Bassam", "Kousa", "b.kousa@oracle.com", "079-032", 0, 1, 0, 0);
    exec_create_user("U-ORCL-05", "C-ORCL", "Areej", "Jarrar", "a.jarrar@oracle.com", "079-033", 0, 1, 0, 0);
    exec_create_user("U-ORCL-06", "C-ORCL", "Khaled", "Saeed", "k.saeed@oracle.com", "079-034", 0, 1, 0, 0);
    exec_create_user("U-VIS-02", "0", "George", "Wassim", "g.wassim@guest.com", "079-035", 0, 0, 0, 1);
    exec_create_user("U-VIS-03", "0", "Dalia", "Mubarak", "d.mubarak@guest.com", "079-036", 0, 0, 0, 1);
    exec_create_user("U-VIS-04", "0", "Hassan", "Ali", "h.ali@guest.com", "079-037", 0, 0, 0, 1);
    exec_create_user("U-VIS-05", "0", "Salma", "Hayek", "s.hayek@guest.com", "079-038", 0, 0, 0, 1);
    exec_create_user("U-VIS-06", "0", "Rami", "Malek", "r.malek@guest.com", "079-039", 0, 0, 0, 1);

    exec_create_vehicle("20-11111", "U-MSFT-01", "Tesla", "Model 3", "White");
    exec_create_vehicle("15-22222", "U-HTU-01", "Hyundai", "Elantra", "Silver");
    exec_create_vehicle("10-33333", "U-MGR-01", "Mercedes", "S-Class", "Black");
    exec_create_vehicle("50-44444", "U-GYM-01", "Ford", "Fusion", "Blue");
    exec_create_vehicle("99-55555", "U-VIS-01", "Kia", "Sephia", "Red");
    exec_create_vehicle("20-00002", "U-MSFT-02", "BMW", "X5", "Black");
    exec_create_vehicle("20-00003", "U-MSFT-03", "Audi", "A4", "White");
    exec_create_vehicle("20-00004", "U-MSFT-04", "Toyota", "Camry", "Silver");
    exec_create_vehicle("20-00005", "U-MSFT-05", "Honda", "Civic", "Blue");
    exec_create_vehicle("20-00006", "U-MSFT-06", "Nissan", "Sunny", "Grey");
    exec_create_vehicle("50-00002", "U-HTU-02", "Kia", "Picanto", "Red");
    exec_create_vehicle("50-00003", "U-HTU-03", "Hyundai", "i10", "White");
    exec_create_vehicle("50-00004", "U-HTU-04", "Ford", "Fiesta", "Black");
    exec_create_vehicle("50-00005", "U-HTU-05", "Mazda", "3", "Red");
    exec_create_vehicle("50-00006", "U-HTU-06", "Chevrolet", "Spark", "Yellow");
    exec_create_vehicle("10-00002", "U-ORCL-02", "Mercedes", "C200", "Black");
    exec_create_vehicle("10-00003", "U-ORCL-03", "Tesla", "Model Y", "White");
    exec_create_vehicle("10-00004", "U-ORCL-04", "Lexus", "IS", "Silver");
    exec_create_vehicle("10-00005", "U-ORCL-05", "Volvo", "XC60", "Grey");
    exec_create_vehicle("10-00006", "U-ORCL-06", "Jeep", "Wrangler", "Green");
    exec_create_vehicle("99-00002", "U-VIS-02", "Rental", "Corolla", "White");
    exec_create_vehicle("99-00003", "U-VIS-03", "Rental", "Accent", "Silver");
    exec_create_vehicle("99-00004", "U-VIS-04", "GMC", "Yukon", "Black");
    exec_create_vehicle("99-00005", "U-VIS-05", "Mitsubishi", "Lancer", "Red");
    exec_create_vehicle("99-00006", "U-VIS-06", "Fiat", "500", "Pink");

    exec_create_slot("S-Z01-A1", "Z-01", "A", 1, 1, SLOT_AVAILABLE);
    exec_create_slot("S-Z02-B1", "Z-02", "B", 1, 1, SLOT_OCCUPIED);
    exec_create_slot("S-Z04-C1", "Z-04", "C", 1, 1, SLOT_AVAILABLE);
    exec_create_slot("S-Z05A-D1", "Z-05A", "D", 1, 1, SLOT_MAINTENANCE);
    exec_create_slot("S-UG1-E1", "Z-06-UG1", "E", 1, 1, SLOT_AVAILABLE);
    exec_create_slot("S-Z01-A2", "Z-01", "A", 2, 2, SLOT_AVAILABLE);
    exec_create_slot("S-Z01-A3", "Z-01", "A", 3, 3, SLOT_AVAILABLE);
    exec_create_slot("S-Z01-A4", "Z-01", "A", 4, 4, SLOT_AVAILABLE);
    exec_create_slot("S-Z01-A5", "Z-01", "A", 5, 5, SLOT_AVAILABLE);
    exec_create_slot("S-Z01-A6", "Z-01", "A", 6, 6, SLOT_AVAILABLE);
    exec_create_slot("S-Z01-A7", "Z-01", "A", 7, 7, SLOT_AVAILABLE);
    exec_create_slot("S-Z01-A8", "Z-01", "A", 8, 8, SLOT_AVAILABLE);
    exec_create_slot("S-Z01-A9", "Z-01", "A", 9, 9, SLOT_AVAILABLE);
    exec_create_slot("S-Z01-A10", "Z-01", "A", 10, 10, SLOT_AVAILABLE);
    exec_create_slot("S-Z01-B1", "Z-01", "B", 1, 11, SLOT_AVAILABLE);
    exec_create_slot("S-Z01-B2", "Z-01", "B", 2, 12, SLOT_AVAILABLE);
    exec_create_slot("S-Z07-C1", "Z-07", "C", 1, 101, SLOT_AVAILABLE);
    exec_create_slot("S-Z07-C2", "Z-07", "C", 2, 102, SLOT_AVAILABLE);
    exec_create_slot("S-Z07-C3", "Z-07", "C", 3, 103, SLOT_AVAILABLE);
    exec_create_slot("S-Z07-C4", "Z-07", "C", 4, 104, SLOT_AVAILABLE);
    exec_create_slot("S-Z07-C5", "Z-07", "C", 5, 105, SLOT_AVAILABLE);
    exec_create_slot("S-Z07-C6", "Z-07", "C", 6, 106, SLOT_AVAILABLE);
    exec_create_slot("S-Z07-C7", "Z-07", "C", 7, 107, SLOT_AVAILABLE);
    exec_create_slot("S-Z07-C8", "Z-07", "C", 8, 108, SLOT_AVAILABLE);
    exec_create_slot("S-Z07-C9", "Z-07", "C", 9, 109, SLOT_AVAILABLE);

    exec_create_sensor("IOT-100", "S-Z01-A1", 95, SENSOR_ACTIVE);
    exec_create_sensor("IOT-101", "S-Z02-B1", 88, SENSOR_ACTIVE);
    exec_create_sensor("IOT-102", "S-Z04-C1", 40, SENSOR_OFFLINE);
    exec_create_sensor("IOT-103", "S-Z05A-D1", 100, SENSOR_MAINTENANCE);
    exec_create_sensor("IOT-104", "S-UG1-E1", 75, SENSOR_ACTIVE);
    exec_create_sensor("IOT-200", "S-Z01-A2", 100, SENSOR_ACTIVE);
    exec_create_sensor("IOT-201", "S-Z01-A3", 98, SENSOR_ACTIVE);
    exec_create_sensor("IOT-202", "S-Z01-A4", 45, SENSOR_ACTIVE);
    exec_create_sensor("IOT-203", "S-Z01-A5", 100, SENSOR_ACTIVE);
    exec_create_sensor("IOT-204", "S-Z01-A6", 12, SENSOR_ACTIVE);
    exec_create_sensor("IOT-205", "S-Z01-A7", 100, SENSOR_ACTIVE);
    exec_create_sensor("IOT-206", "S-Z01-A8", 100, SENSOR_ACTIVE);
    exec_create_sensor("IOT-207", "S-Z01-A9", 92, SENSOR_ACTIVE);
    exec_create_sensor("IOT-208", "S-Z01-A10", 100, SENSOR_ACTIVE);
    exec_create_sensor("IOT-209", "S-Z01-B1", 100, SENSOR_ACTIVE);
    exec_create_sensor("IOT-210", "S-Z01-B2", 85, SENSOR_ACTIVE);
    exec_create_sensor("IOT-211", "S-Z07-C1", 100, SENSOR_ACTIVE);
    exec_create_sensor("IOT-212", "S-Z07-C2", 100, SENSOR_ACTIVE);
    exec_create_sensor("IOT-213", "S-Z07-C3", 30, SENSOR_OFFLINE);
    exec_create_sensor("IOT-214", "S-Z07-C4", 100, SENSOR_ACTIVE);
    exec_create_sensor("IOT-215", "S-Z07-C5", 100, SENSOR_ACTIVE);
    exec_create_sensor("IOT-216", "S-Z07-C6", 100, SENSOR_ACTIVE);
    exec_create_sensor("IOT-217", "S-Z07-C7", 100, SENSOR_ACTIVE);
    exec_create_sensor("IOT-218", "S-Z07-C8", 99, SENSOR_ACTIVE);
    exec_create_sensor("IOT-219", "S-Z07-C9", 100, SENSOR_ACTIVE);

    exec_parking_entry("U-MSFT-02", "20-00002", "S-Z01-A2");
    exec_parking_entry("U-MSFT-03", "20-00003", "S-Z01-A3");
    exec_parking_entry("U-HTU-02", "50-00002", "S-Z01-A4");
    exec_parking_entry("U-ORCL-02", "10-00002", "S-Z01-A5");
    exec_parking_entry("U-VIS-02", "99-00002", "S-Z01-B1");
    exec_parking_entry("U-VIS-03", "99-00003", "S-Z07-C1");

    exec_send_notification("U-MSFT-02", "Welcome! Your pass is active.", NOTIF_RECEIPT);
    exec_send_notification("U-HTU-02", "Reminder: Student parking ends at 10 PM.", NOTIF_WARNING);
    exec_send_notification("U-VIS-02", "Visitor access granted for Gate 2.", NOTIF_ALERT);
    exec_send_notification("U-ORCL-05", "Payment receipt for Monthly Sub: $50", NOTIF_RECEIPT);

    printf(">>> Flushing buffers to disk...\n");
    buffer_flush_all(&tm_company);
    buffer_flush_all(&tm_user);
    buffer_flush_all(&tm_vehicle);
    buffer_flush_all(&tm_zone);
    buffer_flush_all(&tm_slot);
    buffer_flush_all(&tm_sensor);

    printf(">>>  KHBP Data Generation Complete.\n");
}

void run_test_cases_runner() {
    printf("\n=== RUNNING SYSTEM TEST CASES ===\n");

    printf("\n>>> TEST CASE 1: Company & User CRUD Lifecycle\n");
    exec_create_company("C-TEST-100", "TechNova Solutions", 101);
    exec_create_user("U-TEST-100", "C-TEST-100", "Alice", "Tester",
                     "alice@tech.com", "079-999", 0, 1, 0, 0);
    exec_read_user("U-TEST-100");
    exec_update_user_email("U-TEST-100", "alice.new@tech.com");
    exec_read_user("U-TEST-100");

    printf("\n>>> TEST CASE 2: Vehicle Registration & Duplicate Edge Case\n");
    exec_create_vehicle("XX-5555", "U-TEST-100", "Honda", "Civic", "Red");
    exec_create_vehicle("XX-5555", "U-TEST-100", "Honda", "Civic", "Red");
    exec_read_vehicle("XX-5555");

    printf("\n>>> TEST CASE 3: Infrastructure Setup (Zone & Slot)\n");
    exec_create_zone("Z-TEST-A", "Test Zone A", "North Wing", 10, 2.50, 800, 1800, LAYOUT_LINEAR);
    exec_create_slot("S-TEST-A1", "Z-TEST-A", "A", 1, 1, SLOT_AVAILABLE);
    exec_read_slot("S-TEST-A1");

    printf("\n>>> TEST CASE 4: IoT Sensor Signal & Updates\n");
    exec_create_sensor("IOT-T1", "S-TEST-A1", 100, SENSOR_ACTIVE);
    exec_update_sensor_signal("IOT-T1", true);
    exec_read_sensor("IOT-T1");

    printf("\n>>> TEST CASE 5: Parking Entry Transaction (Happy Path)\n");
    exec_parking_entry("U-TEST-100", "XX-5555", "S-TEST-A1");
    exec_read_slot("S-TEST-A1");

    printf("\n>>> TEST CASE 6: Double Booking Edge Case\n");
    exec_create_slot("S-TEST-A2", "Z-TEST-A", "A", 1, 2, SLOT_AVAILABLE);
    exec_parking_entry("U-TEST-100", "XX-5555", "S-TEST-A2");

    printf("\n>>> TEST CASE 7: Company Reserved Slot Assignment\n");
    exec_create_slot("S-TEST-VIP", "Z-TEST-A", "V", 1, 99, SLOT_AVAILABLE);
    exec_assign_slot_company("S-TEST-VIP", "C-TEST-100");
    exec_read_slot("S-TEST-VIP");

    printf("\n>>> TEST CASE 8: Parking Exit & Fee Calculation\n");
    exec_parking_exit("XX-5555");
    exec_get_session_history("XX-5555");

    printf("\n>>> TEST CASE 9: Notification System (Send & Read)\n");
    exec_send_notification("U-TEST-100", "Please update your permit.", NOTIF_ALERT);
    exec_get_user_inbox("U-TEST-100");
    exec_mark_notification_read("MSG-SIM-001");

    printf("\n>>> TEST CASE 10: Cascade Delete Logic (Destructive)\n");
    exec_delete_company("C-TEST-100");
    exec_read_user("U-TEST-100");
    exec_read_vehicle("XX-5555");
    exec_read_slot("S-TEST-VIP");

    printf("\n=== TEST RUN COMPLETE ===\n");
}

#pragma region Simulation Engines

#pragma region Update/Read Simulation Functions

void sim_exec_read_company(int uid, char *id) {
    char action[] = "select companies";

    if (acquire_lock(ENTITY_COMPANY, SHARED_LOCK) == STATUS_ERROR) return;

    printf("User %d: %s. Started.\n", uid, action);

    CompanyData *c = (CompanyData *) record_get(&tm_company, id);

    usleep(2000000);

    if (c) free(c);

    printf("User %d: end. Release lock.\n", uid);
    release_lock(ENTITY_COMPANY);
}

void sim_exec_update_company(int uid, char *id, char *new_name) {
    char action[] = "update companies";
    if (acquire_lock(ENTITY_COMPANY, EXECUTE_LOCK) == STATUS_ERROR) return;

    printf("User %d: %s. Started.\n", uid, action);

    CompanyData *c = (CompanyData *) record_get(&tm_company, id);
    if (c) {
        strcpy(c->company_name, new_name);
        record_update(&tm_company, id, c);
        free(c);
    }
    usleep(2000000);

    printf("User %d: end. Release lock.\n", uid);
    release_lock(ENTITY_COMPANY);
}

void sim_exec_read_user(int uid, char *id) {
    char action[] = "select users";
    if (acquire_lock(ENTITY_USER, SHARED_LOCK) == STATUS_ERROR) return;
    printf("User %d: %s. Started.\n", uid, action);

    UserData *u = (UserData *) record_get(&tm_user, id);
    usleep(2000000);
    if (u) free(u);

    printf("User %d: end. Release lock.\n", uid);
    release_lock(ENTITY_USER);
}

void sim_exec_update_user(int uid, char *id, char *new_email) {
    char action[] = "update users";
    if (acquire_lock(ENTITY_USER, EXECUTE_LOCK) == STATUS_ERROR) return;
    printf("User %d: %s. Started.\n", uid, action);

    UserData *u = (UserData *) record_get(&tm_user, id);
    if (u) {
        strcpy(u->email, new_email);
        record_update(&tm_user, id, u);
        free(u);
    }
    usleep(2000000);

    printf("User %d: end. Release lock.\n", uid);
    release_lock(ENTITY_USER);
}

void sim_exec_read_vehicle(int uid, char *id) {
    char action[] = "select vehicles";
    if (acquire_lock(ENTITY_VEHICLE, SHARED_LOCK) == STATUS_ERROR) return;
    printf("User %d: %s. Started.\n", uid, action);

    VehicleData *v = (VehicleData *) record_get(&tm_vehicle, id);
    usleep(2000000);
    if (v) free(v);

    printf("User %d: end. Release lock.\n", uid);
    release_lock(ENTITY_VEHICLE);
}

void sim_exec_update_vehicle(int uid, char *id, char *new_color) {
    char action[] = "update vehicles";
    if (acquire_lock(ENTITY_VEHICLE, EXECUTE_LOCK) == STATUS_ERROR) return;
    printf("User %d: %s. Started.\n", uid, action);

    VehicleData *v = (VehicleData *) record_get(&tm_vehicle, id);
    if (v) {
        strcpy(v->color, new_color);
        record_update(&tm_vehicle, id, v);
        free(v);
    }
    usleep(2000000);

    printf("User %d: end. Release lock.\n", uid);
    release_lock(ENTITY_VEHICLE);
}

void sim_exec_read_zone(int uid, char *id) {
    char action[] = "select zones";
    if (acquire_lock(ENTITY_ZONE, SHARED_LOCK) == STATUS_ERROR) return;
    printf("User %d: %s. Started.\n", uid, action);

    ParkingZoneData *z = (ParkingZoneData *) record_get(&tm_zone, id);
    usleep(2000000);
    if (z) free(z);

    printf("User %d: end. Release lock.\n", uid);
    release_lock(ENTITY_ZONE);
}

void sim_exec_update_zone(int uid, char *id, double new_rate) {
    char action[] = "update zones";
    if (acquire_lock(ENTITY_ZONE, EXECUTE_LOCK) == STATUS_ERROR) return;
    printf("User %d: %s. Started.\n", uid, action);

    ParkingZoneData *z = (ParkingZoneData *) record_get(&tm_zone, id);
    if (z) {
        z->hourly_rate = new_rate;
        record_update(&tm_zone, id, z);
        free(z);
    }
    usleep(2000000);

    printf("User %d: end. Release lock.\n", uid);
    release_lock(ENTITY_ZONE);
}

void sim_exec_read_slot(int uid, char *id) {
    char action[] = "select slots";
    if (acquire_lock(ENTITY_SLOT, SHARED_LOCK) == STATUS_ERROR) return;
    printf("User %d: %s. Started.\n", uid, action);

    ParkingSlotData *s = (ParkingSlotData *) record_get(&tm_slot, id);
    usleep(2000000);
    if (s) free(s);

    printf("User %d: end. Release lock.\n", uid);
    release_lock(ENTITY_SLOT);
}

void sim_exec_update_slot(int uid, char *id, char *new_comp) {
    char action[] = "update slots";
    if (acquire_lock(ENTITY_SLOT, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_COMPANY, SHARED_LOCK) == STATUS_ERROR) {
        release_lock(ENTITY_SLOT);
        return;
    }

    printf("User %d: %s. Started.\n", uid, action);

    ParkingSlotData *s = (ParkingSlotData *) record_get(&tm_slot, id);
    if (s) {
        strcpy(s->assigned_company_id, new_comp);
        record_update(&tm_slot, id, s);
        free(s);
    }
    usleep(2000000);

    printf("User %d: end. Release lock.\n", uid);
    release_lock(ENTITY_COMPANY);
    release_lock(ENTITY_SLOT);
}

void sim_exec_read_sensor(int uid, char *id) {
    char action[] = "select sensors";
    if (acquire_lock(ENTITY_SENSOR, SHARED_LOCK) == STATUS_ERROR) return;
    printf("User %d: %s. Started.\n", uid, action);

    SensorData *s = (SensorData *) record_get(&tm_sensor, id);
    usleep(2000000);
    if (s) free(s);

    printf("User %d: end. Release lock.\n", uid);
    release_lock(ENTITY_SENSOR);
}

void sim_exec_update_sensor(int uid, char *id, bool occ) {
    char action[] = "update sensors";
    if (acquire_lock(ENTITY_SENSOR, EXECUTE_LOCK) == STATUS_ERROR) return;
    printf("User %d: %s. Started.\n", uid, action);

    SensorData *s = (SensorData *) record_get(&tm_sensor, id);
    if (s) {
        s->is_occupied = occ;
        record_update(&tm_sensor, id, s);
        free(s);
    }
    usleep(2000000);

    printf("User %d: end. Release lock.\n", uid);
    release_lock(ENTITY_SENSOR);
}

void sim_exec_read_session(int uid, char *id) {
    char action[] = "select sessions";
    if (acquire_lock(ENTITY_SESSION, SHARED_LOCK) == STATUS_ERROR) return;
    printf("User %d: %s. Started.\n", uid, action);

    int count = 0;
    int *results = index_get_secondary_results(fk_session_vehicle, id, &count);
    if (results) free(results);

    usleep(2000000);

    printf("User %d: end. Release lock.\n", uid);
    release_lock(ENTITY_SESSION);
}

void sim_exec_insert_session(int uid, char *user, char *plate, char *slot) {
    char action[] = "insert session";

    if (acquire_lock(ENTITY_SESSION, EXECUTE_LOCK) == STATUS_ERROR) return;
    if (acquire_lock(ENTITY_SLOT, EXECUTE_LOCK) == STATUS_ERROR) {
        release_lock(ENTITY_SESSION);
        return;
    }

    printf("User %d: %s. Started.\n", uid, action);

    ParkingSessionData sess;
    sprintf(sess.id, "SES-SIM-%d", rand());
    strcpy(sess.user_id, user);
    strcpy(sess.vehicle_plate, plate);
    strcpy(sess.slot_id, slot);
    sess.status = SESSION_ACTIVE;
    sess.is_active = true;

    record_insert(&tm_session, &sess, sess.id);

    usleep(2000000);

    printf("User %d: end. Release lock.\n", uid);
    release_lock(ENTITY_SLOT);
    release_lock(ENTITY_SESSION);
}

void sim_exec_read_notif(int uid, char *user_id) {
    char action[] = "select notifications";
    if (acquire_lock(ENTITY_NOTIFICATION, SHARED_LOCK) == STATUS_ERROR) return;
    printf("User %d: %s. Started.\n", uid, action);

    int count = 0;
    int *results = index_get_secondary_results(fk_notification_user, user_id, &count);
    if (results) free(results);

    usleep(2000000);

    printf("User %d: end. Release lock.\n", uid);
    release_lock(ENTITY_NOTIFICATION);
}

void sim_exec_send_notif(int uid, char *target_user) {
    char action[] = "insert notification";
    if (acquire_lock(ENTITY_NOTIFICATION, EXECUTE_LOCK) == STATUS_ERROR) return;
    printf("User %d: %s. Started.\n", uid, action);

    NotificationData n;
    sprintf(n.id, "MSG-SIM-%d", rand());
    strcpy(n.user_id, target_user);
    strcpy(n.message, "Simulated Msg");
    n.is_active = true;

    record_insert(&tm_notif, &n, n.id);

    usleep(2000000);

    printf("User %d: end. Release lock.\n", uid);
    release_lock(ENTITY_NOTIFICATION);
}

#pragma endregion

typedef struct {
    int user_id;
    EntityType target_table;
    LockMode mode;
} SimArgs;

void *dynamic_simulation_worker(void *args) {
    SimArgs *data = (SimArgs *) args;
    int u = data->user_id;

    switch (data->target_table) {
        case ENTITY_COMPANY:
            if (data->mode == SHARED_LOCK) sim_exec_read_company(u, "C-MSFT");
            else sim_exec_update_company(u, "C-MSFT", "Microsoft Sim Update");
            break;
        case ENTITY_USER:
            if (data->mode == SHARED_LOCK) sim_exec_read_user(u, "U-MSFT-01");
            else sim_exec_update_user(u, "U-MSFT-01", "sim@test.com");
            break;
        case ENTITY_VEHICLE:
            if (data->mode == SHARED_LOCK) sim_exec_read_vehicle(u, "20-00002");
            else sim_exec_update_vehicle(u, "20-00002", "SimColor");
            break;
        case ENTITY_ZONE:
            if (data->mode == SHARED_LOCK) sim_exec_read_zone(u, "Z-01");
            else sim_exec_update_zone(u, "Z-01", 99.99);
            break;
        case ENTITY_SLOT:
            if (data->mode == SHARED_LOCK) sim_exec_read_slot(u, "S-Z01-A2");
            else sim_exec_update_slot(u, "S-Z01-A2", "C-ZAIN");
            break;
        case ENTITY_SENSOR:
            if (data->mode == SHARED_LOCK) sim_exec_read_sensor(u, "IOT-200");
            else sim_exec_update_sensor(u, "IOT-200", true);
            break;
        case ENTITY_SESSION:
            if (data->mode == SHARED_LOCK) sim_exec_read_session(u, "20-00002");
            else sim_exec_insert_session(u, "U-MSFT-01", "20-00002", "S-Z01-A2");
            break;
        case ENTITY_NOTIFICATION:
            if (data->mode == SHARED_LOCK) sim_exec_read_notif(u, "U-MSFT-01");
            else sim_exec_send_notif(u, "U-MSFT-01");
            break;
        default:
            break;
    }

    free(data);
    return NULL;
}

void run_consistency_simulation() {
    int num_users;
    printf("\n--- SIMULATION ---\n");
    printf("how many users 1-x? ");
    scanf("%d", &num_users);

    if (num_users <= 0 || num_users > 20) return;

    pthread_t *threads = malloc(sizeof(pthread_t) * num_users);
    SimArgs **all_args = malloc(sizeof(SimArgs *) * num_users);

    for (int i = 0; i < num_users; i++) {
        all_args[i] = malloc(sizeof(SimArgs));
        all_args[i]->user_id = i + 1;

        printf("\nuser %d: which table (1:company, 2:user, 3:vehicle, 4:zone, 5:slot, 6:sensor, 7:session, 8:notif)? ",
               i + 1);
        int t_choice;
        scanf("%d", &t_choice);

        switch (t_choice) {
            case 1:
                all_args[i]->target_table = ENTITY_COMPANY;
                break;
            case 2:
                all_args[i]->target_table = ENTITY_USER;
                break;
            case 3:
                all_args[i]->target_table = ENTITY_VEHICLE;
                break;
            case 4:
                all_args[i]->target_table = ENTITY_ZONE;
                break;
            case 5:
                all_args[i]->target_table = ENTITY_SLOT;
                break;
            case 6:
                all_args[i]->target_table = ENTITY_SENSOR;
                break;
            case 7:
                all_args[i]->target_table = ENTITY_SESSION;
                break;
            case 8:
                all_args[i]->target_table = ENTITY_NOTIFICATION;
                break;
            default:
                all_args[i]->target_table = ENTITY_COMPANY;
        }

        printf("operation: 1: select, 2: insert/update? ");
        int op_choice;
        scanf("%d", &op_choice);

        if (op_choice == 1) {
            all_args[i]->mode = SHARED_LOCK;
        } else {
            all_args[i]->mode = EXECUTE_LOCK;
        }
    }

    printf("\n-------------------------\n");

    for (int i = 0; i < num_users; i++) {
        pthread_create(&threads[i], NULL, dynamic_simulation_worker, all_args[i]);
        usleep(50000); // 50ms stagger
    }

    for (int i = 0; i < num_users; i++) {
        pthread_join(threads[i], NULL);
    }

    free(threads);
    free(all_args);
    printf("-------------------------\n");
}

#pragma endregion

#pragma endregion


#pragma region UI

void ui_manage_companies() {
    int sub_choice = -1;
    char id[ID_LEN], name[MAX_NAME];
    int building;

    while (sub_choice != 0) {
        printf("\n--- MANAGE COMPANIES ---\n");
        printf("1. Add New Company\n2. Find Company by ID\n3. List All Companies\n");
        printf("4. Update Company Name\n5. Delete Company (Deep Cascade)\n0. Back\nAction: ");
        scanf("%d", &sub_choice);

        switch (sub_choice) {
            case 1:
                printf("ID: ");
                scanf("%s", id);
                printf("Name: ");
                scanf(" %[^\n]", name); // Fix: Allow spaces
                printf("Building #: ");
                scanf("%d", &building);
                exec_create_company(id, name, building);
                break;
            case 2:
                printf("ID: ");
                scanf("%s", id);
                exec_read_company(id);
                break;
            case 3:
                exec_list_all_companies();
                break;
            case 4:
                printf("ID: ");
                scanf("%s", id);
                printf("New Name: ");
                scanf(" %[^\n]", name);
                exec_update_company_name(id, name);
                break;
            case 5:
                printf("ID to Delete: ");
                scanf("%s", id);
                printf("Confirm (1=Yes): ");
                int c;
                scanf("%d", &c);
                if (c == 1) exec_delete_company(id);
                break;
        }
    }
}

void ui_manage_users() {
    int sub_choice = -1;
    char id[ID_LEN], comp[ID_LEN], fn[MAX_NAME], ln[MAX_NAME], em[MAX_EMAIL], ph[MAX_PHONE];
    int is_stu, is_emp, is_riz, is_vis;

    while (sub_choice != 0) {
        printf("\n--- MANAGE USERS ---\n");
        printf("1. Create User\n2. Read User\n3. List All\n4. Update Email\n");
        printf("5. Delete User\n6. Find by Company\n0. Back\nAction: ");
        scanf("%d", &sub_choice);

        switch (sub_choice) {
            case 1:
                printf("ID: ");
                scanf("%s", id);
                printf("Company ID (0=None): ");
                scanf("%s", comp);
                printf("First Name: ");
                scanf("%s", fn);
                printf("Last Name: ");
                scanf("%s", ln);
                printf("Email: ");
                scanf("%s", em);
                printf("Phone: ");
                scanf("%s", ph);
                printf("Is Student (1/0): ");
                scanf("%d", &is_stu);
                printf("Is Employee (1/0): ");
                scanf("%d", &is_emp);
                printf("Is RizUp (1/0): ");
                scanf("%d", &is_riz);
                printf("Is Visitor (1/0): ");
                scanf("%d", &is_vis);
                exec_create_user(id, comp, fn, ln, em, ph, is_stu, is_emp, is_riz, is_vis);
                break;
            case 2:
                printf("ID: ");
                scanf("%s", id);
                exec_read_user(id);
                break;
            case 3:
                exec_list_all_users();
                break;
            case 4:
                printf("ID: ");
                scanf("%s", id);
                printf("New Email: ");
                scanf("%s", em);
                exec_update_user_email(id, em);
                break;
            case 5:
                printf("ID: ");
                scanf("%s", id);
                printf("Confirm (1=Yes): ");
                int c;
                scanf("%d", &c);
                if (c == 1) exec_delete_user(id);
                break;
            case 6:
                printf("Company ID: ");
                scanf("%s", comp);
                exec_get_users_by_company(comp);
                break;
        }
    }
}

void ui_manage_vehicles() {
    int sub_choice = -1;
    char plate[ID_LEN], uid[ID_LEN], make[MAX_NAME], model[MAX_MODEL], color[MAX_NAME];

    while (sub_choice != 0) {
        printf("\n--- MANAGE VEHICLES ---\n");
        printf("1. Register\n2. Find\n3. List All\n4. Update Color\n5. Delete\n6. Find by Owner\n0. Back\nAction: ");
        scanf("%d", &sub_choice);

        switch (sub_choice) {
            case 1:
                printf("Plate: ");
                scanf("%s", plate);
                printf("Owner ID: ");
                scanf("%s", uid);
                printf("Make: ");
                scanf(" %[^\n]", make);
                printf("Model: ");
                scanf(" %[^\n]", model);
                printf("Color: ");
                scanf("%s", color);
                exec_create_vehicle(plate, uid, make, model, color);
                break;
            case 2:
                printf("Plate: ");
                scanf("%s", plate);
                exec_read_vehicle(plate);
                break;
            case 3:
                exec_list_all_vehicles();
                break;
            case 4:
                printf("Plate: ");
                scanf("%s", plate);
                printf("New Color: ");
                scanf("%s", color);
                exec_update_vehicle_color(plate, color);
                break;
            case 5:
                printf("Plate: ");
                scanf("%s", plate);
                printf("Confirm (1=Yes): ");
                int c;
                scanf("%d", &c);
                if (c == 1) exec_delete_vehicle(plate);
                break;
            case 6:
                printf("Owner ID: ");
                scanf("%s", uid);
                exec_get_vehicles_by_owner(uid);
                break;
        }
    }
}

void ui_manage_zones() {
    int sub_choice = -1;
    char id[ID_LEN], name[MAX_NAME], loc[MAX_LOC];
    int cap, start, end, layout;
    double rate;

    while (sub_choice != 0) {
        printf("\n--- MANAGE ZONES ---\n");
        printf("1. Add Zone\n2. View Zone\n3. List Zones\n4. Update Rules\n5. Delete Zone\n0. Back\nAction: ");
        scanf("%d", &sub_choice);

        switch (sub_choice) {
            case 1:
                printf("ID: ");
                scanf("%s", id);
                printf("Name: ");
                scanf(" %[^\n]", name);
                printf("Location: ");
                scanf(" %[^\n]", loc);
                printf("Capacity: ");
                scanf("%d", &cap);
                printf("Rate ($): ");
                scanf("%lf", &rate);
                printf("Start (0800): ");
                scanf("%d", &start);
                printf("End (1800): ");
                scanf("%d", &end);
                printf("Layout (0/1/2): ");
                scanf("%d", &layout);
                exec_create_zone(id, name, loc, cap, rate, start, end, layout);
                break;
            case 2:
                printf("ID: ");
                scanf("%s", id);
                exec_read_zone(id);
                break;
            case 3:
                exec_list_all_zones();
                break;
            case 4:
                printf("ID: ");
                scanf("%s", id);
                printf("New Rate: ");
                scanf("%lf", &rate);
                printf("New Start: ");
                scanf("%d", &start);
                printf("New End: ");
                scanf("%d", &end);
                exec_update_zone_rules(id, rate, start, end);
                break;
            case 5:
                printf("ID: ");
                scanf("%s", id);
                printf("Confirm (1=Yes): ");
                int c;
                scanf("%d", &c);
                if (c == 1) exec_delete_zone(id);
                break;
        }
    }
}

void ui_manage_slots() {
    int sub_choice = -1;
    char id[ID_LEN], zid[ID_LEN], cid[ID_LEN], row[5];
    int col, num, status;

    while (sub_choice != 0) {
        printf("\n--- MANAGE SLOTS ---\n");
        printf("1. Add Slot\n2. Find Slot\n3. Reserve for Company\n4. Delete Slot\n5. List by Zone\n0. Back\nAction: ");
        scanf("%d", &sub_choice);

        switch (sub_choice) {
            case 1:
                printf("ID: ");
                scanf("%s", id);
                printf("Zone ID: ");
                scanf("%s", zid);
                printf("Row: ");
                scanf("%s", row);
                printf("Col: ");
                scanf("%d", &col);
                printf("Num: ");
                scanf("%d", &num);
                printf("Status (0=Free, 2=Maint): ");
                scanf("%d", &status);
                exec_create_slot(id, zid, row, col, num, status);
                break;
            case 2:
                printf("ID: ");
                scanf("%s", id);
                exec_read_slot(id);
                break;
            case 3:
                printf("Slot ID: ");
                scanf("%s", id);
                printf("Company ID: ");
                scanf("%s", cid);
                exec_assign_slot_company(id, cid);
                break;
            case 4:
                printf("ID: ");
                scanf("%s", id);
                printf("Confirm (1=Yes): ");
                int c;
                scanf("%d", &c);
                if (c == 1) exec_delete_slot(id);
                break;
            case 5:
                printf("Zone ID: ");
                scanf("%s", zid);
                exec_list_slots_in_zone(zid);
                break;
        }
    }
}

void ui_manage_sensors() {
    int sub_choice = -1;
    char id[ID_LEN], sid[ID_LEN];
    int bat, stat, signal;

    while (sub_choice != 0) {
        printf("\n--- MANAGE SENSORS ---\n");
        printf("1. Register\n2. Status\n3. Simulate Signal\n4. Delete\n5. List All\n6. Find by Slot\n0. Back\nAction: ");
        scanf("%d", &sub_choice);

        switch (sub_choice) {
            case 1:
                printf("ID: ");
                scanf("%s", id);
                printf("Slot ID: ");
                scanf("%s", sid);
                printf("Battery: ");
                scanf("%d", &bat);
                printf("Status: ");
                scanf("%d", &stat);
                exec_create_sensor(id, sid, bat, stat);
                break;
            case 2:
                printf("ID: ");
                scanf("%s", id);
                exec_read_sensor(id);
                break;
            case 3:
                printf("ID: ");
                scanf("%s", id);
                printf("Signal (1=Car, 0=Empty): ");
                scanf("%d", &signal);
                exec_update_sensor_signal(id, (bool) signal);
                break;
            case 4:
                printf("ID: ");
                scanf("%s", id);
                printf("Confirm (1=Yes): ");
                int c;
                scanf("%d", &c);
                if (c == 1) exec_delete_sensor(id);
                break;
            case 5:
                exec_list_all_sensors();
                break;
            case 6:
                printf("Slot ID: ");
                scanf("%s", sid);
                exec_get_sensors_by_slot(sid);
                break;
        }
    }
}

void ui_manage_sessions() {
    int sub_choice = -1;
    char uid[ID_LEN], plate[ID_LEN], sid[ID_LEN], sessid[ID_LEN];

    while (sub_choice != 0) {
        printf("\n--- MANAGE SESSIONS ---\n");
        printf("1. ENTRY GATE\n2. EXIT GATE\n3. Find Session\n4. History\n0. Back\nAction: ");
        scanf("%d", &sub_choice);

        switch (sub_choice) {
            case 1:
                printf("User ID: ");
                scanf("%s", uid);
                printf("Plate: ");
                scanf("%s", plate);
                printf("Slot ID: ");
                scanf("%s", sid);
                exec_parking_entry(uid, plate, sid);
                break;
            case 2:
                printf("Plate at Gate: ");
                scanf("%s", plate);
                exec_parking_exit(plate);
                break;
            case 3:
                printf("Session ID: ");
                scanf("%s", sessid);
                exec_read_session(sessid);
                break;
            case 4:
                printf("Plate: ");
                scanf("%s", plate);
                exec_get_session_history(plate);
                break;
        }
    }
}

void ui_manage_notifications() {
    int sub_choice = -1;
    char id[ID_LEN], uid[ID_LEN], msg[MAX_MSG];
    int type;

    while (sub_choice != 0) {
        printf("\n--- MANAGE NOTIFICATIONS ---\n");
        printf("1. Send\n2. Inbox\n3. Read Msg\n4. Mark Read\n5. Delete\n0. Back\nAction: ");
        scanf("%d", &sub_choice);

        switch (sub_choice) {
            case 1:
                printf("Target User ID: ");
                scanf("%s", uid);
                printf("Type (0=Alert): ");
                scanf("%d", &type);
                printf("Message: ");
                scanf(" %[^\n]", msg); // Fix: Allow spaces
                exec_send_notification(uid, msg, type);
                break;
            case 2:
                printf("User ID: ");
                scanf("%s", uid);
                exec_get_user_inbox(uid);
                break;
            case 3:
                printf("Msg ID: ");
                scanf("%s", id);
                exec_read_notification(id);
                break;
            case 4:
                printf("Msg ID: ");
                scanf("%s", id);
                exec_mark_notification_read(id);
                break;
            case 5:
                printf("Msg ID: ");
                scanf("%s", id);
                printf("Confirm (1=Yes): ");
                int c;
                scanf("%d", &c);
                if (c == 1) exec_delete_notification(id);
                break;
        }
    }
}

#pragma endregion


int main() {

    initialize_system();

    int main_choice = -1;

    while (main_choice != 0) {
        printf("\n=========================================\n");
        printf("      PARKFLOW DBMS - MAIN MENU\n");
        printf("=========================================\n");
        printf(" [DATA MANAGEMENT]\n");
        printf("  1. Manage Companies\n");
        printf("  2. Manage Users\n");
        printf("  3. Manage Vehicles\n");
        printf("  4. Manage Parking Zones\n");
        printf("  5. Manage Parking Slots\n");
        printf("  6. Manage Sensors (IoT)\n");
        printf("  7. Manage Sessions (Entry/Exit)\n");
        printf("  8. Manage Notifications\n");
        printf("\n [TESTING & SIMULATION]\n");
        printf("  9.  Run Concurrency Simulation\n");
        printf("  10. Add Test Data (KHBP Seed)\n");
        printf("  11. Run Test Cases Runner\n");
        printf("\n  0. Shutdown System\n");
        printf("=========================================\n");
        printf("Select Module: ");

        if (scanf("%d", &main_choice) != 1) {
            while (getchar() != '\n'); // Clear buffer
            main_choice = -1;
        }

        switch (main_choice) {
            case 1:
                ui_manage_companies();
                break;
            case 2:
                ui_manage_users();
                break;
            case 3:
                ui_manage_vehicles();
                break;
            case 4:
                ui_manage_zones();
                break;
            case 5:
                ui_manage_slots();
                break;
            case 6:
                ui_manage_sensors();
                break;
            case 7:
                ui_manage_sessions();
                break;
            case 8:
                ui_manage_notifications();
                break;

            case 9:
                run_consistency_simulation();
                break;
            case 10:
                test_data();
                break;
            case 11:
                run_test_cases_runner();
                break;

            case 0:
                perform_shutdown();
                break;
            default:
                printf("Invalid selection.\n");
        }
    }

    return 0;
}