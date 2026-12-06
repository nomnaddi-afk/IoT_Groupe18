#include "AttendanceManager.h"
#include "sqlite3.h"
#include <iostream>
#include <sstream>
#include <iomanip>

AttendanceManager::AttendanceManager(const std::string& dbPath, int toleranceMin, int dureeMin)
    : dbPath(dbPath), toleranceMinutes(toleranceMin), dureeSeanceMinutes(dureeMin),
      currentSeanceId(-1), heureDebutSeance(0), seanceActive(false) {
    initDatabase();
    seedTestData();
}

std::string AttendanceManager::formatTime(time_t t) {
    char buffer[32];
    struct tm* tm_info = localtime(&t);
    strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", tm_info);
    return std::string(buffer);
}

void AttendanceManager::initDatabase() {
    sqlite3* db;
    if (sqlite3_open(dbPath.c_str(), &db) != SQLITE_OK) {
        std::cerr << "[ERREUR DB] Impossible d'ouvrir la base: " << sqlite3_errmsg(db) << std::endl;
        return;
    }

    const char* sql = R"(
        PRAGMA foreign_keys = ON;
        CREATE TABLE IF NOT EXISTS etudiants (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            uid_rfid TEXT UNIQUE NOT NULL,
            cne TEXT UNIQUE NOT NULL,
            nom TEXT NOT NULL,
            prenom TEXT NOT NULL
        );
        CREATE TABLE IF NOT EXISTS seances (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            titre TEXT NOT NULL,
            date_seance DATE NOT NULL,
            heure_debut TIME NOT NULL,
            statut_seance TEXT DEFAULT 'EN_COURS'
        );
        CREATE TABLE IF NOT EXISTS emargements (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            etudiant_id INTEGER NOT NULL,
            seance_id INTEGER NOT NULL,
            heure_scan DATETIME,
            statut TEXT NOT NULL CHECK(statut IN ('A_L_HEURE', 'EN_RETARD', 'ABSENT')),
            duree_retard_sec INTEGER DEFAULT 0,
            FOREIGN KEY (etudiant_id) REFERENCES etudiants(id) ON DELETE CASCADE,
            FOREIGN KEY (seance_id) REFERENCES seances(id) ON DELETE CASCADE,
            UNIQUE(etudiant_id, seance_id)
        );
        CREATE TABLE IF NOT EXISTS logs_securite (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            uid_tente TEXT NOT NULL,
            type_alerte TEXT NOT NULL,
            date_heure DATETIME DEFAULT CURRENT_TIMESTAMP
        );
    )";

    char* errMsg = nullptr;
    if (sqlite3_exec(db, sql, nullptr, nullptr, &errMsg) != SQLITE_OK) {
        std::cerr << "[ERREUR SQL] " << errMsg << std::endl;
        sqlite3_free(errMsg);
    }
    sqlite3_close(db);
}

void AttendanceManager::seedTestData() {
    sqlite3* db;
    sqlite3_open(dbPath.c_str(), &db);
    const char* sql = R"(
        INSERT OR IGNORE INTO etudiants (uid_rfid, cne, nom, prenom) VALUES 
        ('A1B2C3D4', 'G130001', 'CHIGUER', 'Ayoub'),
        ('E5F6G7H8', 'G130002', 'ELAGGUIDI', 'Hafsa'),
        ('11223344', 'G130003', 'JAABARI', 'Rida'),
        ('55667788', 'G130004', 'DOUAGHRI', 'Hiba');
    )";
    sqlite3_exec(db, sql, nullptr, nullptr, nullptr);
    sqlite3_close(db);
}

void AttendanceManager::demarrerSeance(const std::string& titre, time_t customStartTime) {
    heureDebutSeance = (customStartTime == 0) ? time(nullptr) : customStartTime;
    seanceActive = true;

    sqlite3* db;
    sqlite3_open(dbPath.c_str(), &db);

    std::string fullTime = formatTime(heureDebutSeance);
    std::string dateStr = fullTime.substr(0, 10);
    std::string timeStr = fullTime.substr(11, 8);

    std::string sql = "INSERT INTO seances (titre, date_seance, heure_debut, statut_seance) VALUES ('" +
                      titre + "', '" + dateStr + "', '" + timeStr + "', 'EN_COURS');";

    sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr);
    currentSeanceId = static_cast<int>(sqlite3_last_insert_rowid(db));
    sqlite3_close(db);

    std::cout << "\n[SEANCE DEMARREE] ID=" << currentSeanceId << " | " << titre 
              << " | Debut: " << fullTime << std::endl;
}

void AttendanceManager::verifierExpirationSeance() {
    if (!seanceActive) return;
    double elapsedSeconds = difftime(time(nullptr), heureDebutSeance);
    if (elapsedSeconds >= dureeSeanceMinutes * 60) {
        std::cout << "\n[AUTO-CLOTURE] Duree de " << dureeSeanceMinutes << " min atteinte !" << std::endl;
        cloturerSeance();
    }
}

ScanResult AttendanceManager::traiterScan(const std::string& uid) {
    verifierExpirationSeance();

    if (!seanceActive) {
        return {ScanStatus::SEANCE_CLOTUREE, "Aucune seance active ou seance deja cloturee.", "", 0};
    }

    sqlite3* db;
    sqlite3_open(dbPath.c_str(), &db);
    sqlite3_stmt* stmt;

    // 1. واش الكارطا مسجلة عند شي طالب؟
    int etudiantId = -1;
    std::string nomComplet = "";
    const char* queryEtudiant = "SELECT id, nom, prenom FROM etudiants WHERE uid_rfid = ?;";
    sqlite3_prepare_v2(db, queryEtudiant, -1, &stmt, nullptr);
    sqlite3_bind_text(stmt, 1, uid.c_str(), -1, SQLITE_STATIC);

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        etudiantId = sqlite3_column_int(stmt, 0);
        std::string nom = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
        std::string prenom = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
        nomComplet = nom + " " + prenom;
    }
    sqlite3_finalize(stmt);

    // حالة بطاقة مجهولة (TOKEN_INCONNU)
    if (etudiantId == -1) {
        std::string logSql = "INSERT INTO logs_securite (uid_tente, type_alerte) VALUES ('" + uid + "', 'TOKEN_INCONNU');";
        sqlite3_exec(db, logSql.c_str(), nullptr, nullptr, nullptr);
        sqlite3_close(db);
        return {ScanStatus::TOKEN_INCONNU, "ALERTE: Badge inconnu (" + uid + ")", "Inconnu", 0};
    }

    // 2. واش الطالب ديجا دوز الكارطا فهاد الحصة؟ (Anti-doublon)
    const char* queryDoublon = "SELECT id FROM emargements WHERE etudiant_id = ? AND seance_id = ?;";
    sqlite3_prepare_v2(db, queryDoublon, -1, &stmt, nullptr);
    sqlite3_bind_int(stmt, 1, etudiantId);
    sqlite3_bind_int(stmt, 2, currentSeanceId);

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        sqlite3_finalize(stmt);
        std::string logSql = "INSERT INTO logs_securite (uid_tente, type_alerte) VALUES ('" + uid + "', 'DOUBLON');";
        sqlite3_exec(db, logSql.c_str(), nullptr, nullptr, nullptr);
        sqlite3_close(db);
        return {ScanStatus::DOUBLON, "REFUSE: Deja pointe pour cette seance.", nomComplet, 0};
    }
    sqlite3_finalize(stmt);

    // 3. حساب التوقيت وقاعدة 15 دقيقة
    time_t maintenant = time(nullptr);
    int diffSecondes = static_cast<int>(difftime(maintenant, heureDebutSeance));
    int limiteSecondes = toleranceMinutes * 60;

    std::string statutStr;
    ScanStatus statusEnum;
    int retardSec = 0;

    if (diffSecondes <= limiteSecondes) {
        statutStr = "A_L_HEURE";
        statusEnum = ScanStatus::A_L_HEURE;
    } else {
        statutStr = "EN_RETARD";
        statusEnum = ScanStatus::EN_RETARD;
        retardSec = diffSecondes - limiteSecondes;
    }

    // 4. تسجيل الحضور في قاعدة البيانات
    std::string heureScanStr = formatTime(maintenant);
    std::ostringstream insertSql;
    insertSql << "INSERT INTO emargements (etudiant_id, seance_id, heure_scan, statut, duree_retard_sec) VALUES ("
              << etudiantId << ", " << currentSeanceId << ", '" << heureScanStr << "', '" 
              << statutStr << "', " << retardSec << ");";

    sqlite3_exec(db, insertSql.str().c_str(), nullptr, nullptr, nullptr);
    sqlite3_close(db);

    std::string msg = (statusEnum == ScanStatus::A_L_HEURE) 
                      ? "VALIDE: Present a l'heure." 
                      : "RETARD: Enregistre avec " + std::to_string(retardSec / 60) + " min de retard.";

    return {statusEnum, msg, nomComplet, retardSec};
}

void AttendanceManager::cloturerSeance() {
    if (!seanceActive) return;

    sqlite3* db;
    sqlite3_open(dbPath.c_str(), &db);

    // تسجيل جميع الطلبة اللي ما سجلوش الحضور كغائبين (ABSENT)
    std::ostringstream absentSql;
    absentSql << "INSERT INTO emargements (etudiant_id, seance_id, heure_scan, statut, duree_retard_sec) "
              << "SELECT id, " << currentSeanceId << ", NULL, 'ABSENT', 0 FROM etudiants "
              << "WHERE id NOT IN (SELECT etudiant_id FROM emargements WHERE seance_id = " << currentSeanceId << ");";

    sqlite3_exec(db, absentSql.str().c_str(), nullptr, nullptr, nullptr);

    // تحديث حالة الحصة إلى CLOTUREE
    std::string updateSeance = "UPDATE seances SET statut_seance = 'CLOTUREE' WHERE id = " + std::to_string(currentSeanceId) + ";";
    sqlite3_exec(db, updateSeance.c_str(), nullptr, nullptr, nullptr);

    sqlite3_close(db);
    seanceActive = false;
    std::cout << "[SEANCE CLOTUREE] Les absents ont ete enregistres automatiquement." << std::endl;
}