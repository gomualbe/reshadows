#include "i18n.h"

#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

/* Only Latin-1 characters: that is what the launcher's font atlas holds. */
static const struct { const char *it, *en, *fr, *de, *es; } T[] = {
    /* menus */
    {"Gioca", "Play", "Jouer", "Spielen", "Jugar"},
    {"Grafica", "Graphics", "Graphismes", "Grafik", "Gráficos"},
    {"Comandi", "Controls", "Commandes", "Steuerung", "Controles"},
    {"Audio e lingua", "Audio and language", "Son et langue", "Ton und Sprache", "Audio e idioma"},
    {"Esci", "Quit", "Quitter", "Beenden", "Salir"},
    {"Riprendi", "Resume", "Reprendre", "Fortsetzen", "Continuar"},
    {"Esci dal gioco", "Quit the game", "Quitter le jeu", "Spiel beenden", "Salir del juego"},
    {"PAUSA", "PAUSED", "PAUSE", "PAUSE", "PAUSA"},
    {"Esci da ReShadows?", "Quit ReShadows?", "Quitter ReShadows ?", "ReShadows beenden?", "¿Salir de ReShadows?"},
    {"Esci dal gioco?", "Quit the game?", "Quitter le jeu ?", "Spiel beenden?", "¿Salir del juego?"},
    /* button hints */
    {"Conferma", "Confirm", "Confirmer", "Bestätigen", "Confirmar"},
    {"Annulla", "Cancel", "Annuler", "Abbrechen", "Cancelar"},
    {"Scegli", "Choose", "Choisir", "Auswählen", "Elegir"},
    {"Seleziona", "Select", "Sélectionner", "Auswählen", "Seleccionar"},
    {"Cambia", "Change", "Modifier", "Ändern", "Cambiar"},
    {"Indietro", "Back", "Retour", "Zurück", "Atrás"},
    {"Scheda", "Tab", "Onglet", "Reiter", "Pestaña"},
    {"Cancella", "Clear", "Effacer", "Löschen", "Borrar"},
    {"Predefiniti", "Defaults", "Par défaut", "Standard", "Por defecto"},
    {"Invio", "Enter", "Entrée", "Enter", "Intro"},
    {"Canc", "Del", "Suppr", "Entf", "Supr"},
    {"Mouse / touch", "Mouse / touch", "Souris / tactile", "Maus / Touch", "Ratón / táctil"},
    {"Tastiera", "Keyboard", "Clavier", "Tastatur", "Teclado"},
    /* main screen */
    {"Preparazione in corso... %d%%", "Preparing... %d%%", "Préparation en cours... %d%%", "Vorbereitung läuft... %d%%", "Preparando... %d%%"},
    {"Copio i file dalla tua ISO. Non serve altro.", "Copying the files from your ISO. Nothing else to do.",
     "Copie des fichiers de votre ISO. Rien d'autre à faire.", "Dateien werden aus deiner ISO kopiert. Mehr ist nicht nötig.",
     "Copiando los archivos de tu ISO. No hace falta nada más."},
    {"Pronto a giocare", "Ready to play", "Prêt à jouer", "Bereit zum Spielen", "Listo para jugar"},
    {"Gioco non trovato", "Game not found", "Jeu introuvable", "Spiel nicht gefunden", "Juego no encontrado"},
    {"La tua copia è stata verificata.", "Your copy has been verified.", "Votre copie a été vérifiée.",
     "Deine Kopie wurde überprüft.", "Tu copia ha sido verificada."},
    {"Premi Gioca e scegli la tua ISO (ULES01237).", "Press Play and choose your ISO (ULES01237).",
     "Appuyez sur Jouer et choisissez votre ISO (ULES01237).", "Wähle Spielen und dann deine ISO (ULES01237).",
     "Pulsa Jugar y elige tu ISO (ULES01237)."},
    {"Il gioco parte in questa finestra.", "The game starts in this window.", "Le jeu démarre dans cette fenêtre.",
     "Das Spiel startet in diesem Fenster.", "El juego se inicia en esta ventana."},
    {"Schermo intero, filtri, rendering,", "Full screen, filters, rendering,", "Plein écran, filtres, rendu,",
     "Vollbild, Filter, Rendering,", "Pantalla completa, filtros, renderizado,"},
    {"risoluzione interna e formato.", "internal resolution and aspect ratio.", "résolution interne et format.",
     "interne Auflösung und Bildformat.", "resolución interna y formato."},
    {"Rimappa ogni tasto, anche i tasti dorsali", "Remap every button, even the back buttons",
     "Réassignez chaque touche, même les touches arrière", "Jede Taste neu belegen, auch die Rücktasten",
     "Reasigna cada botón, también los traseros"},
    {"della Steam Deck (L4, L5, R4, R5).", "of the Steam Deck (L4, L5, R4, R5).", "du Steam Deck (L4, L5, R4, R5).",
     "des Steam Deck (L4, L5, R4, R5).", "de la Steam Deck (L4, L5, R4, R5)."},
    {"Inglese, francese, tedesco, spagnolo, italiano.", "English, French, German, Spanish, Italian.",
     "Anglais, français, allemand, espagnol, italien.", "Englisch, Französisch, Deutsch, Spanisch, Italienisch.",
     "Inglés, francés, alemán, español, italiano."},
    {"E il volume del gioco.", "And the game's volume.", "Et le volume du jeu.", "Und die Lautstärke des Spiels.", "Y el volumen del juego."},
    {"Chiude ReShadows (ti chiediamo conferma).", "Closes ReShadows (you will be asked to confirm).",
     "Ferme ReShadows (une confirmation est demandée).", "Schließt ReShadows (mit Rückfrage).", "Cierra ReShadows (se pide confirmación)."},
    {"Avvio in corso...", "Starting...", "Démarrage...", "Wird gestartet...", "Iniciando..."},
    {"Immagine UMD (ISO)", "UMD image (ISO)", "Image UMD (ISO)", "UMD-Abbild (ISO)", "Imagen UMD (ISO)"},
    /* settings */
    {"No", "No", "Non", "Nein", "No"},
    {"Sì", "Yes", "Oui", "Ja", "Sí"},
    {"Nitido", "Sharp", "Net", "Scharf", "Nítido"},
    {"Morbido", "Smooth", "Lissé", "Weich", "Suave"},
    {"Come l'originale", "Like the original", "Comme l'original", "Wie im Original", "Como el original"},
    {"Sempre morbido", "Always smooth", "Toujours lissé", "Immer weich", "Siempre suave"},
    {"Sempre nitido", "Always sharp", "Toujours net", "Immer scharf", "Siempre nítido"},
    {"Originale (480:272)", "Original (480:272)", "Original (480:272)", "Original (480:272)", "Original (480:272)"},
    {"Schermo intero", "Full screen", "Plein écran", "Vollbild", "Pantalla completa"},
    {"Su Steam Deck resta a schermo intero.", "On Steam Deck it stays full screen.", "Sur Steam Deck, reste en plein écran.",
     "Auf dem Steam Deck bleibt es im Vollbild.", "En Steam Deck se queda a pantalla completa."},
    {"Filtro immagine", "Image filter", "Filtre d'image", "Bildfilter", "Filtro de imagen"},
    {"Come viene ingrandita l'immagine della PSP.", "How the PSP picture is enlarged.", "Comment l'image de la PSP est agrandie.",
     "Wie das PSP-Bild vergrößert wird.", "Cómo se amplía la imagen de la PSP."},
    {"Filtro texture", "Texture filter", "Filtre de textures", "Texturfilter", "Filtro de texturas"},
    {"Morbido sempre, nitido sempre, o come il gioco.", "Always smooth, always sharp, or as the game asks.",
     "Toujours lissé, toujours net, ou comme le jeu.", "Immer weich, immer scharf oder wie im Spiel.", "Siempre suave, siempre nítido o como el juego."},
    {"Rendering", "Rendering", "Rendu", "Rendering", "Renderizado"},
    {"Software o scheda grafica (OpenGL).", "Software or graphics card (OpenGL).", "Logiciel ou carte graphique (OpenGL).",
     "Software oder Grafikkarte (OpenGL).", "Software o tarjeta gráfica (OpenGL)."},
    {"Risoluzione interna", "Internal resolution", "Résolution interne", "Interne Auflösung", "Resolución interna"},
    {"Solo con la scheda grafica: più alta è, più nitido è il 3D.", "Graphics card only: the higher it is, the sharper the 3D.",
     "Carte graphique uniquement : plus elle est haute, plus la 3D est nette.", "Nur mit Grafikkarte: je höher, desto schärfer das 3D-Bild.",
     "Solo con tarjeta gráfica: cuanto más alta, más nítido el 3D."},
    {"Formato", "Aspect ratio", "Format", "Bildformat", "Formato"},
    {"Schermo largo (solo con la scheda grafica): l'immagine 3D si allarga, i menu restano centrati.",
     "Widescreen (graphics card only): the 3D picture gets wider, the menus stay centred.",
     "Écran large (carte graphique uniquement) : l'image 3D s'élargit, les menus restent centrés.",
     "Breitbild (nur mit Grafikkarte): Das 3D-Bild wird breiter, die Menüs bleiben zentriert.",
     "Pantalla ancha (solo con tarjeta gráfica): la imagen 3D se ensancha, los menús quedan centrados."},
    {"Lingua", "Language", "Langue", "Sprache", "Idioma"},
    {"Dei menu di ReShadows, subito, e del gioco.", "Of ReShadows' menus, at once, and of the game.",
     "Des menus de ReShadows, tout de suite, et du jeu.", "Der ReShadows-Menüs, sofort, und des Spiels.",
     "De los menús de ReShadows, al momento, y del juego."},
    {"Volume", "Volume", "Volume", "Lautstärke", "Volumen"},
    {"Volume generale del gioco.", "The game's overall volume.", "Volume général du jeu.", "Gesamtlautstärke des Spiels.", "Volumen general del juego."},
    {"dal prossimo avvio", "from the next start", "au prochain démarrage", "ab dem nächsten Start", "desde el próximo inicio"},
    {"Vale dal prossimo avvio del gioco.", "Takes effect the next time the game starts.", "Prend effet au prochain démarrage du jeu.",
     "Gilt ab dem nächsten Start des Spiels.", "Se aplica la próxima vez que se inicie el juego."},
    /* controls */
    {"Nomi dei tasti: %s", "Button names: %s", "Noms des touches : %s", "Tastennamen: %s", "Nombres de los botones: %s"},
    {"Premi il tasto da assegnare. Per assegnare B (Cerchio) tienilo premuto.", "Press the button to assign. To assign B (Circle), hold it down.",
     "Appuyez sur la touche à assigner. Pour assigner B (Rond), maintenez-la.", "Drücke die gewünschte Taste. Für B (Kreis) gedrückt halten.",
     "Pulsa el botón que quieras asignar. Para asignar B (Círculo), mantenlo pulsado."},
    {"Premi un tasto...", "Press a button...", "Appuyez...", "Taste drücken...", "Pulsa un botón..."},
    {"Croce", "Cross", "Croix", "Kreuz", "Cruz"},
    {"Cerchio", "Circle", "Rond", "Kreis", "Círculo"},
    {"Quadrato", "Square", "Carré", "Quadrat", "Cuadrado"},
    {"Triangolo", "Triangle", "Triangle", "Dreieck", "Triángulo"},
    {"Croce direzionale su", "D-pad up", "Croix directionnelle haut", "Steuerkreuz oben", "Cruceta arriba"},
    {"Croce direzionale giù", "D-pad down", "Croix directionnelle bas", "Steuerkreuz unten", "Cruceta abajo"},
    {"Croce direzionale sinistra", "D-pad left", "Croix directionnelle gauche", "Steuerkreuz links", "Cruceta izquierda"},
    {"Croce direzionale destra", "D-pad right", "Croix directionnelle droite", "Steuerkreuz rechts", "Cruceta derecha"},
    {"Analogico su", "Stick up", "Stick haut", "Stick oben", "Stick arriba"},
    {"Analogico giù", "Stick down", "Stick bas", "Stick unten", "Stick abajo"},
    {"Analogico sinistra", "Stick left", "Stick gauche", "Stick links", "Stick izquierda"},
    {"Analogico destra", "Stick right", "Stick droite", "Stick rechts", "Stick derecha"},
    {"Su", "Up", "Haut", "Hoch", "Arriba"},
    {"Giù", "Down", "Bas", "Runter", "Abajo"},
    {"Sinistra", "Left", "Gauche", "Links", "Izquierda"},
    {"Destra", "Right", "Droite", "Rechts", "Derecha"},
    {"Levetta sin. destra", "Left stick right", "Stick G droite", "L-Stick rechts", "Stick izq. derecha"},
    {"Levetta sin. sinistra", "Left stick left", "Stick G gauche", "L-Stick links", "Stick izq. izquierda"},
    {"Levetta sin. giù", "Left stick down", "Stick G bas", "L-Stick unten", "Stick izq. abajo"},
    {"Levetta sin. su", "Left stick up", "Stick G haut", "L-Stick oben", "Stick izq. arriba"},
    {"Levetta des. destra", "Right stick right", "Stick D droite", "R-Stick rechts", "Stick der. derecha"},
    {"Levetta des. sinistra", "Right stick left", "Stick D gauche", "R-Stick links", "Stick der. izquierda"},
    {"Levetta des. giù", "Right stick down", "Stick D bas", "R-Stick unten", "Stick der. abajo"},
    {"Levetta des. su", "Right stick up", "Stick D haut", "R-Stick oben", "Stick der. arriba"},
    /* preparing the ISO */
    {"Impossibile aprire il file ISO.", "The ISO file cannot be opened.", "Impossible d'ouvrir le fichier ISO.",
     "Die ISO-Datei kann nicht geöffnet werden.", "No se puede abrir el archivo ISO."},
    {"Il file non è un'immagine ISO valida.", "The file is not a valid ISO image.", "Le fichier n'est pas une image ISO valide.",
     "Die Datei ist kein gültiges ISO-Abbild.", "El archivo no es una imagen ISO válida."},
    {"Memoria insufficiente.", "Not enough memory.", "Mémoire insuffisante.", "Nicht genug Arbeitsspeicher.", "Memoria insuficiente."},
    {"Questa non è Tenchu: Shadow Assassins europea (ULES01237).", "This is not the European Tenchu: Shadow Assassins (ULES01237).",
     "Ce n'est pas la version européenne de Tenchu: Shadow Assassins (ULES01237).",
     "Das ist nicht die europäische Version von Tenchu: Shadow Assassins (ULES01237).",
     "Esta no es la versión europea de Tenchu: Shadow Assassins (ULES01237)."},
    {"Scrittura dei file del gioco non riuscita (spazio su disco?).", "The game files could not be written (disk space?).",
     "Impossible d'écrire les fichiers du jeu (espace disque ?).", "Die Spieldateien konnten nicht geschrieben werden (Speicherplatz?).",
     "No se pudieron escribir los archivos del juego (¿espacio en disco?)."},
    {"BOOT.BIN mancante nell'immagine.", "BOOT.BIN is missing from the image.", "BOOT.BIN est absent de l'image.",
     "BOOT.BIN fehlt im Abbild.", "Falta BOOT.BIN en la imagen."},
    {"BOOT.BIN non riconosciuto.", "BOOT.BIN not recognised.", "BOOT.BIN non reconnu.", "BOOT.BIN nicht erkannt.", "BOOT.BIN no reconocido."},
    {"Scrittura di boot_reloc.elf non riuscita.", "boot_reloc.elf could not be written.", "Impossible d'écrire boot_reloc.elf.",
     "boot_reloc.elf konnte nicht geschrieben werden.", "No se pudo escribir boot_reloc.elf."},
    {"Versione del gioco diversa da quella supportata.", "This version of the game is not the supported one.",
     "Cette version du jeu n'est pas celle prise en charge.", "Diese Version des Spiels wird nicht unterstützt.",
     "Esta versión del juego no es la compatible."},
};

static int g_lang = RS_LANG_IT;

void rs_i18n_set(int lang) { if (lang >= 0 && lang < RS_LANG_N) g_lang = lang; }

int rs_i18n_system(void) {
    static const char *const CODE[RS_LANG_N] = {"en", "fr", "de", "es", "it"};
    int n = 0, found = -1;
    SDL_Locale **l = SDL_GetPreferredLocales(&n);
    for (int i = 0; l && i < n && found < 0; i++)
        for (int k = 0; k < RS_LANG_N; k++)
            if (l[i]->language && !SDL_strcasecmp(l[i]->language, CODE[k])) found = k;
    SDL_free(l);
    return found < 0 ? RS_LANG_EN : found;
}

const char *rs_tr(const char *it) {
    if (g_lang == RS_LANG_IT || !it) return it;
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++)
        if (!strcmp(it, T[i].it))
            return g_lang == RS_LANG_EN ? T[i].en : g_lang == RS_LANG_FR ? T[i].fr : g_lang == RS_LANG_DE ? T[i].de : T[i].es;
    return it;
}
