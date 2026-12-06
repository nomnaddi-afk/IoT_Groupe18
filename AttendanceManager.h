#ifndef ATTENDANCEMANAGER_H
#define ATTENDANCEMANAGER_H

#include <string>
#include <vector>
#include <ctime>

// الحالات الممكنة لعملية المسح
enum class ScanStatus {
    A_L_HEURE,
    EN_RETARD,
    DOUBLON,
    TOKEN_INCONNU,
    SEANCE_CLOTUREE
};

struct ScanResult {
    ScanStatus status;
    std::string message;
    std::string nomComplet;
    int retardSecondes;
};

class AttendanceManager {
private:
    std::string dbPath;
    int toleranceMinutes;
    int dureeSeanceMinutes;
    int currentSeanceId;
    time_t heureDebutSeance;
    bool seanceActive;

    // دوال داخلية للتعامل مع SQLite وتوقيت النظام
    void initDatabase();
    void seedTestData();
    std::string formatTime(time_t t);

public:
    AttendanceManager(const std::string& dbPath, int toleranceMin, int dureeMin);
    
    // بدء حصة جديدة (وقت البداية كيتاخد أوتوماتيكياً ولا تقدر تحددو للتجربة)
    void demarrerSeance(const std::string& titre, time_t customStartTime = 0);
    
    // الدالة الرئيسية: معالجة بطاقة RFID (الـ Logique ديالك)
    ScanResult traiterScan(const std::string& uid);
    
    // إغلاق الحصة وتسجيل الغيابات أوتوماتيكياً
    void cloturerSeance();
    
    // التحقق واش فاتت ساعتين باش تتسد الحصة أوتوماتيكياً
    void verifierExpirationSeance();
};

#endif