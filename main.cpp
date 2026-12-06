#include <iostream>
#include <string>
#include "AttendanceManager.h"

int main() {
    // تهيئة النظام: قاعدة البيانات، 15 دقيقة تسامح، 120 دقيقة مدة الحصة
    AttendanceManager manager("projet_iot_bdd.db", 15, 120);

    std::cout << "=== SYSTEME DE POINTAGE IOT (MODE SIMULATION) ===" << std::endl;
    std::cout << "Choisissez un mode de test :" << std::endl;
    std::cout << "1. Seance normale (Debut maintenant)" << std::endl;
    std::cout << "2. Simuler une seance commencee il y a 20 minutes (pour tester les RETARDS)" << std::endl;
    std::cout << "Votre choix (1 ou 2) : ";
    
    int choix;
    std::cin >> choix;

    if (choix == 2) {
        // نرجعو وقت البداية بـ 20 دقيقة للوراء باش نجربو حالة التأخر
        time_t ilYa20Min = time(nullptr) - (20 * 60);
        manager.demarrerSeance("Module IoT - Test Retard", ilYa20Min);
    } else {
        manager.demarrerSeance("Module IoT - Groupe 18");
    }

    std::cout << "\nBadges de test disponibles :" << std::endl;
    std::cout << " - A1B2C3D4 (CHIGUER Ayoub)" << std::endl;
    std::cout << " - E5F6G7H8 (ELAGGUIDI Hafsa)" << std::endl;
    std::cout << " - 11223344 (JAABARI Rida)" << std::endl;
    std::cout << " - 55667788 (DOUAGHRI Hiba)" << std::endl;
    std::cout << "Commandes : Entrez un UID | 'close' pour cloturer | 'quit' pour quitter\n" << std::endl;

    std::string input;
    while (true) {
        std::cout << "Scanner badge (UID) > ";
        std::cin >> input;

        if (input == "quit") {
            break;
        } else if (input == "close") {
            manager.cloturerSeance();
            break;
        }

        ScanResult res = manager.traiterScan(input);
        std::cout << "   -> Etudiant : " << res.nomComplet << " | " << res.message << "\n" << std::endl;
    }

    return 0;
}