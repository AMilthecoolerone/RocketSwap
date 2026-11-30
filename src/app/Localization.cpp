#include "app/Localization.h"

#include <algorithm>
#include <array>
#include <string>
#include <unordered_map>

namespace rs::app {
namespace {
int g_language = 0;  // English, Spanish, French, German (Arabic data retained)
using Text = std::array<const char*, 5>;
const std::unordered_map<std::string, Text>& Texts() {
    static const std::unordered_map<std::string, Text> values = {
        {"Garage", {"Garage", "Garaje", "Garage", "Garage", "Garage"}},
        {"Customization", {"Customization", "Personalización", "Personnalisation", "Customization", "Anpassung"}},
        {"Game tools", {"Game tools", "Herramientas del juego", "Outils de jeu", "Game tools", "Spielwerkzeuge"}},
        {"Application", {"Application", "Aplicación", "Application", "Application", "Anwendung"}},
        {"Game running", {"Game running", "Juego en ejecución", "Jeu en cours", "Game running", "Spiel läuft"}},
        {"Game idle", {"Game idle", "Juego cerrado", "Jeu fermé", "Game idle", "Spiel geschlossen"}},
        {"Game not detected", {"Game not detected", "Juego no detectado", "Jeu introuvable", "Game not detected", "Spiel nicht erkannt"}},
        {"Prepare your local inventory, visual setup and overlays from one place.", {"Prepare your local inventory, visual setup and overlays from one place.", "Prepara tu inventario local, la apariencia y las superposiciones desde un solo lugar.", "Préparez votre inventaire local, votre apparence et vos superpositions au même endroit.", "Prepare your local inventory, visual setup and overlays from one place.", "Verwalte dein lokales Inventar, das Aussehen und deine Overlays an einem Ort."}},
        {"Browse the item catalogue", {"Browse the item catalogue", "Explorar el catálogo de objetos", "Parcourir le catalogue d’objets", "Browse the item catalogue", "Gegenstandskatalog durchsuchen"}},
        {"Browse and customize titles", {"Browse and customize titles", "Explorar y personalizar títulos", "Parcourir et personnaliser les titres", "Browse and customize titles", "Titel durchsuchen und anpassen"}},
        {"Decals, balls and boost meters", {"Decals, balls and boost meters", "Calcomanías, balones y medidores de turbo", "Stickers, ballons et jauges de boost", "Decals, balls and boost meters", "Aufkleber, Bälle und Boostanzeigen"}},
        {"Browse community maps", {"Browse community maps", "Explorar mapas de la comunidad", "Parcourir les cartes de la communauté", "Browse community maps", "Community-Karten durchsuchen"}},
        {"Review your match history", {"Review your match history", "Consultar tu historial de partidas", "Consulter votre historique de matchs", "Review your match history", "Deinen Spielverlauf ansehen"}},
        {"Configure in-game overlays", {"Configure in-game overlays", "Configurar superposiciones en el juego", "Configurer les superpositions en jeu", "Configure in-game overlays", "Overlays im Spiel konfigurieren"}},
        {"Dashboard", {"Dashboard", "Inicio", "Accueil", "لوحة التحكم", "Übersicht"}},
        {"Items", {"Items", "Objetos", "Objets", "العناصر", "Gegenstände"}},
        {"Spawning", {"Spawning", "Generar objetos", "Génération", "إنشاء العناصر", "Gegenstände erstellen"}},
        {"Equip Items", {"Equip Items", "Equipar objetos", "Équiper", "تجهيز العناصر", "Gegenstände ausrüsten"}},
        {"Titles", {"Titles", "Títulos", "Titres", "الألقاب", "Titel"}},
        {"Rank Spoofing", {"Rank Spoofing", "Rango visual", "Rang visuel", "الرتبة المرئية", "Rang-Anzeige"}},
        {"Name Spoofing", {"Name Spoofing", "Nombre visual", "Nom visuel", "الاسم المرئي", "Namensanzeige"}},
        {"Fake Friends", {"Fake Friends", "Amigos locales", "Amis locaux", "الأصدقاء المحليون", "Lokale Freunde"}},
        {"Custom Textures", {"Custom Textures", "Texturas", "Textures", "الخامات المخصصة", "Eigene Texturen"}},
        {"Car Colors", {"Car Colors", "Colores del coche", "Couleurs voiture", "ألوان السيارة", "Autofarben"}},
        {"Workshop Maps", {"Workshop Maps", "Mapas Workshop", "Cartes Workshop", "خرائط الورشة", "Workshop-Karten"}},
        {"Tracker", {"Tracker", "Seguimiento", "Suivi", "المتتبع", "Tracker"}},
        {"Overlays", {"Overlays", "Superposiciones", "Superpositions", "التراكبات", "Overlays"}},
        {"Input Overlay", {"Input Overlay", "Controles", "Commandes", "عرض التحكم", "Eingabe-Overlay"}},
        {"Miscellaneous", {"Miscellaneous", "Más opciones", "Autres options", "خيارات إضافية", "Weitere Optionen"}},
        {"Console", {"Console", "Consola", "Console", "السجل", "Konsole"}},
        {"Presets", {"Presets", "Perfiles", "Profils", "الإعدادات الجاهزة", "Vorlagen"}},
        {"Updates", {"Updates", "Actualizaciones", "Mises à jour", "التحديثات", "Updates"}},
        {"Launch", {"Launch", "Iniciar", "Lancer", "تشغيل", "Starten"}},
        {"Settings", {"Settings", "Ajustes", "Paramètres", "الإعدادات", "Einstellungen"}},
        {"Welcome back", {"Welcome back", "Bienvenido de nuevo", "Bon retour", "مرحباً بعودتك", "Willkommen zurück"}},
        {"Welcome back,", {"Welcome back,", "Bienvenido de nuevo,", "Bon retour,", "مرحباً بعودتك،", "Willkommen zurück,"}},
        {"Latest updates", {"Latest updates", "Últimas novedades", "Dernières nouveautés", "آخر التحديثات", "Neueste Updates"}},
        {"Launch Rocket League", {"Launch Rocket League", "Iniciar Rocket League", "Lancer Rocket League", "تشغيل Rocket League", "Rocket League starten"}},
        {"Launch game", {"Launch game", "Iniciar juego", "Lancer le jeu", "تشغيل اللعبة", "Spiel starten"}},
        {"Rocket League is running", {"Rocket League is running", "Rocket League está abierto", "Rocket League est ouvert", "Rocket League قيد التشغيل", "Rocket League läuft"}},
        {"Preparing launch...", {"Preparing launch...", "Preparando...", "Préparation...", "جارٍ التحضير...", "Start wird vorbereitet..."}},
        {"Starting...", {"Starting...", "Iniciando...", "Démarrage...", "جارٍ التشغيل...", "Wird gestartet..."}},
        {"Language", {"Language", "Idioma", "Langue", "اللغة", "Sprache"}},
        {"Display language", {"Display language", "Idioma de pantalla", "Langue d’affichage", "لغة العرض", "Anzeigesprache"}},
        {"Feature checks", {"Feature checks", "Comprobaciones", "Vérifications", "فحص الميزات", "Funktionsprüfungen"}},
        {"Status of the application and the connected game at a glance.", {"Status of the application and the connected game at a glance.", "Estado de la aplicación y del juego conectado.", "État de l’application et du jeu connecté.", "حالة التطبيق واللعبة المتصلة.", "Status der Anwendung und des verbundenen Spiels auf einen Blick."}},
        {"Pick a platform and start Rocket League with your configuration.", {"Pick a platform and start Rocket League with your configuration.", "Elige una plataforma e inicia Rocket League con tu configuración.", "Choisissez une plateforme et lancez Rocket League avec votre configuration.", "اختر منصة وشغّل Rocket League بإعداداتك.", "Wähle eine Plattform und starte Rocket League mit deinen Einstellungen."}},
        {"Rocket League location and application preferences.", {"Rocket League location and application preferences.", "Ubicación de Rocket League y preferencias de la aplicación.", "Emplacement de Rocket League et préférences de l’application.", "موقع Rocket League وتفضيلات التطبيق.", "Rocket-League-Installationsort und Anwendungseinstellungen."}},
        {"Cancel", {"Cancel", "Cancel", "Cancel", "Cancel", "Abbrechen"}},
        {"Back", {"Back", "Back", "Back", "Back", "Zurück"}},
        {"Close", {"Close", "Close", "Close", "Close", "Schließen"}},
        {"Scan now", {"Scan now", "Scan now", "Scan now", "Scan now", "Jetzt einlesen"}},
        {"Go to Launch", {"Go to Launch", "Go to Launch", "Go to Launch", "Go to Launch", "Zum Spielstart"}},
        {"Revert all", {"Revert all", "Revert all", "Revert all", "Revert all", "Alle zurücksetzen"}},
        {"Save", {"Save", "Save", "Save", "Save", "Speichern"}},
        {"Apply", {"Apply", "Apply", "Apply", "Apply", "Übernehmen"}},
        {"Swap item", {"Swap item", "Swap item", "Swap item", "Swap item", "Gegenstand tauschen"}},
        {"Spawn item", {"Spawn item", "Spawn item", "Spawn item", "Spawn item", "Gegenstand erstellen"}},
        {"Swap title", {"Swap title", "Swap title", "Swap title", "Swap title", "Titel tauschen"}},
        {"Spawn title", {"Spawn title", "Spawn title", "Spawn title", "Spawn title", "Titel erstellen"}},
        {"Apply swap", {"Apply swap", "Apply swap", "Apply swap", "Apply swap", "Tausch übernehmen"}},
        {"Show owned only", {"Show owned only", "Show owned only", "Show owned only", "Show owned only", "Nur eigene anzeigen"}},
        {"Quick access", {"Quick access", "Acceso rápido", "Accès rapide", "Quick access", "Schnellzugriff"}},
        {"General", {"General", "General", "General", "General", "Allgemein"}},
        {"Appearance", {"Appearance", "Appearance", "Appearance", "Appearance", "Darstellung"}},
        {"Backgrounds", {"Backgrounds", "Backgrounds", "Backgrounds", "Backgrounds", "Hintergründe"}},
        {"About", {"About", "About", "About", "About", "Info"}},
        {"Title catalogue", {"Title catalogue", "Title catalogue", "Title catalogue", "Title catalogue", "Titelkatalog"}},
        {"Custom titles", {"Custom titles", "Custom titles", "Custom titles", "Custom titles", "Eigene Titel"}},
        {"Choose an action", {"Choose an action", "Choose an action", "Choose an action", "Choose an action", "Aktion auswählen"}},
        {"Show your owned items", {"Show your owned items", "Show your owned items", "Show your owned items", "Show your owned items", "Eigene Gegenstände anzeigen"}},
        {"RocketSwap reads the inventory saved on this PC.", {"RocketSwap reads the inventory saved on this PC.", "RocketSwap reads the inventory saved on this PC.", "RocketSwap reads the inventory saved on this PC.", "RocketSwap reads the inventory saved on this PC.", "RocketSwap liest das auf diesem PC gespeicherte Inventar."}},
        {"Launch Rocket League once, wait until the main menu appears, then close the game. Return here and scan your items.", {"Launch Rocket League once, wait until the main menu appears, then close the game. Return here and scan your items.", "Launch Rocket League once, wait until the main menu appears, then close the game. Return here and scan your items.", "Launch Rocket League once, wait until the main menu appears, then close the game. Return here and scan your items.", "Launch Rocket League once, wait until the main menu appears, then close the game. Return here and scan your items.", "Starte Rocket League, warte auf das Hauptmenü und schließe das Spiel. Kehre dann hierher zurück und lies dein Inventar ein."}},
        {"Revert all spawned items?", {"Revert all spawned items?", "Revert all spawned items?", "Revert all spawned items?", "Revert all spawned items?", "Alle erstellten Gegenstände zurücksetzen?"}},
        {"RocketSwap will remove every local item it spawned and create one recovery backup first.", {"RocketSwap will remove every local item it spawned and create one recovery backup first.", "RocketSwap will remove every local item it spawned and create one recovery backup first.", "RocketSwap will remove every local item it spawned and create one recovery backup first.", "RocketSwap will remove every local item it spawned and create one recovery backup first.", "RocketSwap entfernt alle lokal erstellten Gegenstände und legt vorher eine Wiederherstellungssicherung an."}},
        {"Choose the language used by RocketSwap navigation and core actions.", {"Choose the language used by RocketSwap navigation and core actions.", "Choose the language used by RocketSwap navigation and core actions.", "Choose the language used by RocketSwap navigation and core actions.", "Choose the language used by RocketSwap navigation and core actions.", "Wähle die Sprache für die Navigation und die wichtigsten Aktionen von RocketSwap."}},
        {"Page background", {"Page background", "Page background", "Page background", "Page background", "Seitenhintergrund"}},
        {"Preparing...", {"Preparing...", "Preparing...", "Preparing...", "Preparing...", "Wird vorbereitet..."}},
        {"Search", {"Search", "Search", "Search", "Search", "Suchen"}},
        {"Search items and series", {"Search items and series", "Search items and series", "Search items and series", "Search items and series", "Gegenstände und Serien suchen"}},
        {"Theme", {"Theme", "Theme", "Theme", "Theme", "Design"}},
        {"Default", {"Default", "Default", "Default", "Default", "Standard"}},
        {"Reduce motion", {"Reduce motion", "Reduce motion", "Reduce motion", "Reduce motion", "Animationen reduzieren"}},
        {" spawned items will be removed in one operation. Keep Rocket League closed until it finishes.", {" spawned items will be removed in one operation. Keep Rocket League closed until it finishes.", " spawned items will be removed in one operation. Keep Rocket League closed until it finishes.", " spawned items will be removed in one operation. Keep Rocket League closed until it finishes.", " spawned items will be removed in one operation. Keep Rocket League closed until it finishes.", " erstellte Gegenstände werden zusammen entfernt. Lass Rocket League geschlossen, bis der Vorgang abgeschlossen ist."}},
    };
    return values;
}
}

void SetLanguage(int index) { g_language = std::clamp(index, 0, static_cast<int>(LanguageNames().size()) - 1); }
int CurrentLanguage() { return g_language; }
const char* Tr(const char* english) {
    if (!english || g_language == 0) return english;
    const auto found = Texts().find(english);
    return found == Texts().end() ? english : found->second[static_cast<size_t>(g_language == 3 ? 4 : g_language)];
}
const std::vector<std::string>& LanguageNames() {
    static const std::vector<std::string> names = {"English", "Español", "Français", "Deutsch"};
    return names;
}

}  // namespace rs::app
