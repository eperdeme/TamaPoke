#include "i18n.h"
#include "pet.h"        // MED_COUNT
#include "dex.h"
#include "items.h"
#include "move_names.h"
#include "species_names.h"
#include <Preferences.h>

Lang gLang = LANG_DEFAULT;
bool gEnglishSpeciesNames = false;
static_assert(LANG_COUNT == MOVE_NAME_LANG_COUNT, "move-name language order must match Lang");
static_assert(SPECIES_NAME_LANG_COUNT == LANG_COUNT, "species_names.h lang count mismatch");

// Tabla de cadenas [idioma][id]. Sin acentos ni enes: la fuente bitmap del
// firmware no los tiene (por eso el espanol ya iba "Esta", "bano", etc.).
static const char *const STRINGS[LANG_COUNT][STR_COUNT] = {
  // ---------------- ES ----------------
  {
    "Esta evolucionando!", "Nam nam!", "Le gusta!", "Tiene hambre!", "Necesita un bano!",
    "Esta agotado...", "Esta triste...", "Esta rellenito...", "Es SHINY!!", "Esta feliz",
    "GRACIAS! Hasta siempre", "Se ha escapado...", "Adios! Se despide...",
    "HUEVO", "Huevo legendario!?", "Huevo raro!", "Toca el huevo...", "Se mueve!", "Esta a punto!",
    "POKEDEX %u/%u",
    "%s%s Nv.%u",
    "Soltar a %s?", "SI", "NO",
    "%u GOLPES", "FUERZA +%u", "NUEVO RECORD!", "RECORD: %u", "APORREA RAPIDO!",
    "PUNTOS: %u", "Que felicidad!", "+felicidad",
    "AJUSTAR HORA", "HORA", "MIN", "desliza arriba: cancelar", "Idioma",
    "MEDALLA!", "GENIAL!", "RACHA %u DIAS!",
    "RACHA %u  rec %u", "VIN", "BAYA ???", "BAYA ROJA", "BAYA AZUL", "BAYA VERDE",
    "%s   EDAD %lud", "toca el nombre: renombrar",
    "COMBATE", "FUE", "DEF", "VEL", "PES", "ENTRENAR FUERZA",
    "MEDALLAS %d/%d", "toca: volver",
    "NOMBRE:", "toca para volver",
    "COM", "FEL", "ENE", "LIM",
    "REC %u",
    "PROGRESO", "Nv.%u", "%u min para Nv.%u", "EVOLUCION", "Forma final",
    "Listo para evolucionar!", "Sube todo a 40 para evolucionar",
    "Evoluciona en %u niv.", "Descuidos: %u",
    "SON ON", "SON OFF",
    "EVOLUCIONAR", "%s quiere decirte algo...", "%s se siente abandonado...",
    "Evolucionar?", "Mantener forma", "Despedirse?", "Despedirse", "Quedaros juntos",
    "Elige tu inicial",
    "Sin sprites", "Cargalos en la SD",
    "PS", "IV %u",
    "MENU", "AJUSTES", "CERRAR", "EQUIPO %u/6", "EQUIPO", "- vacio -", "%s se une al equipo!", "Equipo lleno: elige a quien sustituir", "Dejarlo ir",
    "STATS", "ENTRENAR", "FUERZA", "VELOCIDAD", "DEFENSA", "Sube sola si esta a gusto",
    "MOVIMIENTOS", "- vacio -", "Elige movimiento", "Toca para cambiar", "POT %u", "ESTADO",
    "%s quiere aprender", "No aprender",
    "%s usa %s", "Es muy eficaz!", "No es muy eficaz...", "No le afecta...",
    "%s ha fallado!", "Golpe critico!", "%s se debilita!", "Se ha herido!",
    "%s: %s", "PARALISIS", "QUEMADURA", "VENENO", "DORMIDO", "CONGELADO", "CONFUSION",
    "Has ganado!", "Has perdido...",
    "%s saca a %s", "Adelante, %s!", "GIMNASIOS", "MEDALLAS %u/8", "ENTRENADOR", "VELOCIDAD +%u", "toca: cambiar avatar", "%u en total", "NORMAL", "DIFICIL",
 "ELEGIDOS %u/%u", "LUCHAR", "BLOQUEADO", "POKEMON", "%s derrotado!", "MEDALLA NUEVA!", "VOL %u", "CAJA %u/%u", "cambiar con %s: elige hueco", "CAJA", "TRAER", "solo con un huevo", "COMBATE LAN", "CREAR", "UNIRSE", "buscando...", "listo!", "version distinta", "crear o unirse", "rival: %u mons", "el rival se fue", "esperando al rival...", "OTRA VEZ", "HUIR", "de que region viene el huevo", "%s +%u", "ya no puede entrenar mas", "ELIGE TU REGION", "RETIRAR", "Retirarla ya?", "la siguiente evoluciona un dia mas tarde", "evoluciona un dia mas tarde",   "FALTA PACK", "SOLTAR", "se va para siempre", "AL EQUIPO", "no se unira a tu equipo",
    "MOCHILA", "MOCHILA VACIA", "EXPLORAR", "Aparece un %s salvaje!", "%s ha huido!",
    "Has escapado!", "No has podido escapar!", "Lanzas una %s", "%s capturado!", "Se ha soltado!",
    "Usas %s", "No ha hecho nada", "Encuentras %s!", "ACTIVAR", "CRIANDO", "LUZ %u", "REINICIAR", "Borrar todo?", "cada bicho, medalla y record se pierde", "TODOS", "CRIADOS", "CAPTURADOS", "SHINY", "nada con este filtro", "HUECO", "NUMERO", "NIVEL", "AUDAZ", "FIRME", "VIVAZ", "RECIO", "ANIMOSO", "SERENO", "HOY", "%u/%u hoy", "cuidado hoy", "bien comido", "limpio", "contento", "descansado", "TIPOS", "ACIERTOS %u", "SUPER EFICAZ CONTRA", "TIEMPO", "ANIMO +%u", "A LA CAJA", "RECIBIENDO SPRITES", "%u archivos", "el juego vuelve al terminar", "ELIGE FORMA", "MINUTOS POR NIVEL", "? ALEATORIO ?", "NIVEL DE DESPEDIDA", "UNA VIDA: %s", "PARTIDA", "HUEVOS: PRIORIZAR NUEVOS", "ECLOSIONADOS",
    "MUSICA", "LIDER DE GIMNASIO", "COMBATE ENTRENADOR", "COMBATE SALVAJE", "VICTORIA", "PANTALLA TITULO", "PUEBLO PALETA", "PUEBLO LAVANDA", "CENTRO POKEMON", "RUTA 1", "Eclosiona un huevo", "Gana una medalla", "Gana %u medallas", "Despidete de un companero", "Racha de %u dias", "Atrapa un Pokemon salvaje", "Sonido apagado: ve a Ajustes", "CANCION NUEVA: %s", "toca: sonar / parar", "PASOS: SI", "PASOS: NO", "%u PASOS!",
    "EQUIPO", "MUNDO", "PUEBLO", "ARENA", "TORRE BATALLA", "NIDO PROFUNDO", "EXPEDICION",
    "TIENDA", "CAFE", "PARQUE", "CENTRO", "MONEDAS %lu", "REVANCHA", "-30%", "PESCA",
    "COSTA", "BOSQUE", "VOLCAN", "RUINAS", "ENVIAR", "RECOGER",
    "PICANTE", "SECO", "DULCE", "AMARGO", "ACIDO",
    "CUIDADO EXTRA", "GRATIS", "RAPIDO", "MAS...", "ARRIBA",
    "PISO %u", "RETAR", "FASE %u/3", "ATRAPAR JEFE", "LANZAR", "TIRA YA!", "MONEDAS +%lu" },
  // ---------------- EN ----------------
  {
    "Evolving!", "Yum yum!", "It likes it!", "It's hungry!", "Needs a bath!",
    "Worn out...", "Feeling sad...", "A bit chubby...", "It's SHINY!!", "It's happy",
    "THANKS! Farewell", "It ran away...", "Bye! Waving goodbye...",
    "EGG", "Legendary egg!?", "Rare egg!", "Tap the egg...", "It moves!", "Almost there!",
    "POKEDEX %u/%u",
    "%s%s Lv.%u",
    "Release %s?", "YES", "NO",
    "%u HITS", "STR +%u", "NEW RECORD!", "BEST: %u", "HIT FAST!",
    "SCORE: %u", "So much fun!", "+happiness",
    "SET TIME", "HOUR", "MIN", "swipe up: cancel", "Lang",
    "MEDAL!", "AWESOME!", "%u DAY STREAK!",
    "STREAK %u  best %u", "BOND", "BERRY ???", "RED BERRY", "BLUE BERRY", "GREEN BERRY",
    "%s   AGE %lud", "tap name: rename",
    "BATTLE", "ATK", "DEF", "SPD", "WGT", "TRAIN STRENGTH",
    "MEDALS %d/%d", "tap: back",
    "NAME:", "tap to go back",
    "FOOD", "JOY", "ENE", "HYG",
    "BEST %u",
    "PROGRESS", "Lv.%u", "%u min to Lv.%u", "EVOLUTION", "Final form",
    "Ready to evolve!", "All needs >=40 to evolve",
    "Evolves in %u lv.", "Slip-ups: %u",
    "SND ON", "SND OFF",
    "EVOLVE!", "%s wants to tell you...", "%s feels abandoned...",
    "Evolve?", "Keep form", "Say goodbye?", "Goodbye", "Stay together",
    "Choose your starter",
    "No sprites", "Load them onto the SD",
    "HP", "IV %u",
    "MENU", "SETTINGS", "CLOSE", "PARTY %u/6", "PARTY", "- empty -", "%s joined the party!", "Party full: pick who to replace", "Let it go",
    "STATS", "TRAINING", "STRENGTH", "SPEED", "DEFENCE", "Grows on its own when happy",
    "MOVES", "- empty -", "Choose a move", "Tap a slot to change", "PWR %u", "STATUS",
    "%s wants to learn", "Do not learn",
    "%s used %s", "Super effective!", "Not very effective...", "It had no effect...",
    "%s missed!", "Critical hit!", "%s fainted!", "It hurt itself!",
    "%s: %s", "PARALYSED", "BURNED", "POISONED", "ASLEEP", "FROZEN", "CONFUSED",
    "You win!", "You lost...",
    "%s sends out %s", "Go, %s!", "GYMS", "BADGES %u/8", "TRAINER",
 "SPEED +%u", "tap: change avatar", "%u earned in all", "EASY", "HARD", "CHOSEN %u/%u", "FIGHT", "LOCKED", "POKEMON", "%s defeated!", "NEW BADGE!", "VOL %u", "BOX %u/%u", "swap with %s: pick a slot", "BOX", "BRING BACK", "only while an egg waits", "LAN BATTLE", "HOST", "JOIN", "searching...", "ready!", "different version", "host or join", "rival: %u mons", "the rival left", "waiting for the rival...", "AGAIN", "RUN", "where this egg comes from", "%s +%u", "trained as far as it can go", "CHOOSE A REGION", "RETIRE", "Retire it early?", "the next one evolves a day later", "evolves a day later",
   "NEEDS PACK", "RELEASE", "gone for good", "TO PARTY", "it will not join your party",
    "BAG", "BAG EMPTY", "EXPLORE", "A wild %s appeared!", "%s fled!",
    "You got away!", "You could not get away!", "You threw a %s", "%s was caught!", "It broke free!",
    "Used %s", "It had no effect", "Found %s!", "MAKE ACTIVE", "RAISING", "LIGHT %u", "RESET GAME", "Erase everything?", "every creature, badge and record is gone", "ALL", "RAISED", "CAUGHT", "SHINY", "nothing matches this filter", "SLOT", "NUMBER", "LEVEL", "BOLD", "STURDY", "BRISK", "HARDY", "EAGER", "CALM", "TODAY", "%u/%u today", "cared for today", "well fed", "clean", "happy", "rested", "TYPES", "CORRECT %u", "SUPER EFFECTIVE VS", "TIME", "JOY +%u", "TO BOX", "RECEIVING SPRITES", "%u files", "the game resumes when done", "CHOOSE FORM", "MINUTES PER LEVEL", "? RANDOM ?", "FAREWELL LEVEL", "ONE LIFE: %s", "GAME", "EGGS: PREFER NEW ONES", "HATCHED",
    "JUKEBOX", "GYM LEADER", "TRAINER BATTLE", "WILD BATTLE", "VICTORY", "TITLE SCREEN", "PALLET TOWN", "LAVENDER TOWN", "POKEMON CENTER", "ROUTE 1", "Hatch an egg", "Win a gym badge", "Win %u gym badges", "Say goodbye to a creature", "%u-day care streak", "Catch a wild Pokemon", "Sound is off: see Settings", "NEW SONG: %s", "tap: play / stop", "STEPS: ON", "STEPS: OFF", "%u STEPS!",
    "TEAM", "WORLD", "TOWN", "ARENA", "BATTLE TOWER", "DEN RAID", "EXPEDITION",
    "MART", "CAFE", "PARK", "CENTER", "COINS %lu", "REMATCH", "-30%", "FISHING",
    "COAST", "FOREST", "VOLCANO", "RUINS", "SEND OUT", "CLAIM",
    "SPICY", "DRY", "SWEET", "BITTER", "SOUR",
    "NURSE CARE", "FREE", "QUICK", "MORE...", "TOP",
    "FLOOR %u", "CHALLENGE", "STAGE %u/3", "CATCH BOSS", "CAST", "REEL NOW!", "COINS +%lu" },
  // ---------------- FR ----------------
  {
    "Il evolue!", "Miam miam!", "Il aime ca!", "Il a faim!", "Besoin d'un bain!",
    "Epuise...", "Triste...", "Un peu rond...", "C'est SHINY!!", "Il est content",
    "MERCI! Adieu", "Il s'est enfui...", "Au revoir!",
    "OEUF", "Oeuf legendaire!?", "Oeuf rare!", "Touche l'oeuf...", "Il bouge!", "Presque la!",
    "POKEDEX %u/%u",
    "%s%s Niv.%u",
    "Relacher %s?", "OUI", "NON",
    "%u COUPS", "FORCE +%u", "NOUVEAU RECORD!", "RECORD: %u", "FRAPPE VITE!",
    "SCORE: %u", "Trop bien!", "+bonheur",
    "REGLER L'HEURE", "HEURE", "MIN", "glisse haut: annuler", "Langue",
    "MEDAILLE!", "SUPER!", "SERIE %u JOURS!",
    "SERIE %u  rec %u", "LIEN", "BAIE ???", "BAIE ROUGE", "BAIE BLEUE", "BAIE VERTE",
    "%s   AGE %lud", "touche le nom: renommer",
    "COMBAT", "ATQ", "DEF", "VIT", "PDS", "ENTRAINER FORCE",
    "MEDAILLES %d/%d", "touche: retour",
    "NOM:", "touche pour revenir",
    "NOUR", "JOIE", "ENE", "HYG",
    "REC %u",
    "PROGRES", "Niv.%u", "%u min pour Niv.%u", "EVOLUTION", "Forme finale",
    "Pret a evoluer!", "Tout a 40 pour evoluer",
    "Evolue dans %u niv.", "Negligences: %u",
    "SON ON", "SON OFF",
    "EVOLUER", "%s veut te parler...", "%s se sent abandonne...",
    "Evoluer?", "Garder forme", "Dire adieu?", "Adieu", "Rester ensemble",
    "Choisis ton starter",
    "Pas de sprites", "Charge-les sur la SD",
    "PV", "IV %u",
    "MENU", "REGLAGES", "FERMER", "EQUIPE %u/6", "EQUIPE", "- vide -", "%s rejoint l'equipe!", "Equipe pleine: qui remplacer?", "Le laisser partir",
    "STATS", "ENTRAINEMENT", "FORCE", "VITESSE", "DEFENSE", "Monte seule s'il est heureux",
    "CAPACITES", "- vide -", "Choisis une capacite", "Touche pour changer", "PUI %u", "STATUT",
    "%s veut apprendre", "Ne pas apprendre",
    "%s utilise %s", "Tres efficace!", "Peu efficace...", "Aucun effet...",
    "%s a rate!", "Coup critique!", "%s est K.O.!", "Il se blesse!",
    "%s: %s", "PARALYSIE", "BRULURE", "POISON", "ENDORMI", "GELE", "CONFUSION",
    "Gagne!", "Perdu...",
    "%s envoie %s", "Vas-y, %s!", "ARENES", "BADGES %u/8", "DRESSEUR", "VITESSE +%u", "touche: changer d'avatar", "%u au total", "NORMAL", "DIFFICILE", "CHOISIS %u/%u", "COMBATTRE", "VERROUILLE", "POKEMON", "%s vaincu!", "NOUVEAU BADGE!", "VOL %u", "BOITE %u/%u", "echanger avec %s: choisis", "BOITE", "RAMENER", "seulement avec un oeuf", "COMBAT LAN", "CREER", "REJOINDRE", "recherche...", "pret!", "version differente", "creer ou rejoindre", "rival: %u mons", "le rival est parti", "en attente du rival...", "ENCORE", "FUIR", "d ou vient cet oeuf", "%s +%u", "ne peut plus progresser", "CHOISIS TA REGION", "RETIRER", "Retirer maintenant?", "le suivant evolue un jour plus tard", "evolue un jour plus tard",
   "PACK REQUIS", "RELACHER", "parti pour de bon", "A L EQUIPE", "ne rejoindra pas l equipe",
    "SAC", "SAC VIDE", "EXPLORER", "Un %s sauvage apparait!", "%s a fui!",
    "Tu as pris la fuite!", "Impossible de fuir!", "Tu lances une %s", "%s est capture!", "Il s est libere!",
    "Tu utilises %s", "Aucun effet", "Tu trouves %s!", "RENDRE ACTIF", "EN ELEVAGE", "LUMIERE %u", "REINITIALISER", "Tout effacer?", "chaque creature, badge et record est perdu", "TOUS", "ELEVES", "CAPTURES", "SHINY", "rien avec ce filtre", "CASE", "NUMERO", "NIVEAU", "AUDACE", "SOLIDE", "VIF", "ROBUSTE", "ARDENT", "CALME", "AUJOURD HUI", "%u/%u aujourd hui", "soigne aujourd hui", "bien nourri", "propre", "content", "repose", "TYPES", "BONNES %u", "SUPER EFFICACE CONTRE", "TEMPS", "JOIE +%u", "A LA BOITE", "RECEPTION DES SPRITES", "%u fichiers", "le jeu reprend a la fin", "CHOISIR FORME", "MINUTES PAR NIVEAU", "? ALEATOIRE ?", "NIVEAU D ADIEU", "UNE VIE: %s", "PARTIE", "OEUFS: NOUVEAUX D'ABORD", "ECLOS",
    "JUKEBOX", "CHAMPION D ARENE", "COMBAT DRESSEUR", "COMBAT SAUVAGE", "VICTOIRE", "ECRAN TITRE", "BOURG PALETTE", "LAVANVILLE", "CENTRE POKEMON", "ROUTE 1", "Fais eclore un oeuf", "Gagne un badge", "Gagne %u badges", "Dis adieu a un compagnon", "Serie de %u jours", "Capture un Pokemon sauvage", "Son coupe: voir Reglages", "NOUVELLE MUSIQUE: %s", "touche: lire / stop", "PAS: OUI", "PAS: NON", "%u PAS!",
    "EQUIPE", "MONDE", "VILLE", "ARENE", "TOUR COMBAT", "ANTRE RAID", "EXPEDITION",
    "BOUTIQUE", "CAFE", "PARC", "CENTRE", "PIECES %lu", "REVANCHE", "-30%", "PECHE",
    "COTE", "FORET", "VOLCAN", "RUINES", "ENVOYER", "RECUPERER",
    "EPICE", "SEC", "SUCRE", "AMER", "ACIDE",
    "SOINS INFIRM.", "GRATUIT", "RAPIDE", "PLUS...", "HAUT",
    "ETAGE %u", "DEFIER", "ETAPE %u/3", "CAPTURER BOSS", "LANCER", "TIRE!", "PIECES +%lu" },
  // ---------------- DE ----------------
  {
    "Entwickelt sich!", "Mampf mampf!", "Gefaellt ihm!", "Hat Hunger!", "Braucht ein Bad!",
    "Erschoepft...", "Traurig...", "Etwas rundlich...", "Es ist SHINY!!", "Es ist froh",
    "DANKE! Lebwohl", "Es ist weg...", "Tschuess! Winkt",
    "EI", "Legendaeres Ei!?", "Seltenes Ei!", "Beruehre das Ei...", "Es bewegt sich!", "Fast soweit!",
    "POKEDEX %u/%u",
    "%s%s Lv.%u",
    "%s freilassen?", "JA", "NEIN",
    "%u TREFFER", "KRAFT +%u", "NEUER REKORD!", "REKORD: %u", "SCHNELL HAUEN!",
    "PUNKTE: %u", "Wie schoen!", "+Freude",
    "ZEIT STELLEN", "STD", "MIN", "hoch wischen: abbruch", "Sprache",
    "MEDAILLE!", "TOLL!", "%u TAGE SERIE!",
    "SERIE %u  rek %u", "BND", "BEERE ???", "ROTE BEERE", "BLAUE BEERE", "GRUENE BEERE",
    "%s   ALTER %lud", "Name tippen: umbenennen",
    "KAMPF", "ANG", "VER", "INI", "GEW", "KRAFT TRAINIEREN",
    "MEDAILLEN %d/%d", "tippen: zurueck",
    "NAME:", "tippen zum zurueck",
    "ESS", "FRO", "ENE", "HYG",
    "REK %u",
    "FORTSCHRITT", "Lv.%u", "%u min bis Lv.%u", "ENTWICKLUNG", "Endform",
    "Bereit zur Entwicklung!", "Alles >=40 zur Entwicklung",
    "Entwickelt in %u Lv.", "Patzer: %u",
    "TON AN", "TON AUS",
    "ENTWICKELN", "%s will dir etwas sagen...", "%s fuehlt sich verlassen...",
    "Entwickeln?", "Form behalten", "Abschied?", "Lebwohl", "Zusammen bleiben",
    "Waehle dein Starter",
    "Keine Sprites", "Auf die SD laden",
    "KP", "IV %u",
    "MENU", "EINSTELLUNGEN", "SCHLIESSEN", "TEAM %u/6", "TEAM", "- leer -", "%s kommt ins Team!", "Team voll: wen ersetzen?", "Ziehen lassen",
    "WERTE", "TRAINING", "STAERKE", "TEMPO", "ABWEHR", "Steigt von selbst bei guter Laune",
    "ATTACKEN", "- leer -", "Attacke waehlen", "Tippen zum Aendern", "STK %u", "STATUS",
    "%s will lernen", "Nicht lernen",
    "%s setzt %s ein", "Sehr effektiv!", "Nicht sehr effektiv...", "Keine Wirkung...",
    "%s hat verfehlt!", "Volltreffer!", "%s wurde besiegt!", "Es verletzt sich!",
    "%s: %s", "PARALYSE", "VERBRANNT", "VERGIFTET", "SCHLAEFT", "GEFROREN", "VERWIRRT",
    "Gewonnen!", "Verloren...",
    "%s schickt %s", "Los, %s!", "ARENEN", "ORDEN %u/8", "TRAINER", "TEMPO +%u", "tippen: Avatar wechseln", "%u insgesamt", "NORMAL", "SCHWER", "GEWAEHLT %u/%u", "KAEMPFEN", "GESPERRT", "POKEMON", "%s besiegt!", "NEUER ORDEN!", "LAUT %u", "BOX %u/%u", "mit %s tauschen: waehle", "BOX", "ZURUECK", "nur mit einem Ei", "LAN KAMPF", "HOSTEN", "BEITRETEN", "suche...", "bereit!", "andere Version", "hosten oder beitreten", "Gegner: %u", "der Gegner ist weg", "warte auf den Gegner...", "NOCHMAL", "FLUCHT", "woher dieses Ei kommt", "%s +%u", "kann nicht weiter trainieren", "WAEHLE DEINE REGION", "VERABSCHIEDEN", "Jetzt verabschieden?", "das naechste entwickelt sich einen Tag spaeter", "entwickelt sich einen Tag spaeter",
   "PACK FEHLT", "FREILASSEN", "fuer immer weg", "INS TEAM", "kommt nicht ins team",
    "BEUTEL", "BEUTEL LEER", "ERKUNDEN", "Ein wildes %s erscheint!", "%s ist geflohen!",
    "Du bist entkommen!", "Flucht gescheitert!", "Du wirfst einen %s", "%s gefangen!", "Es ist entkommen!",
    "%s benutzt", "Keine Wirkung", "%s gefunden!", "AKTIV MACHEN", "WIRD AUFGEZOGEN", "LICHT %u", "ZURUCKSETZEN", "Alles loschen?", "jedes Wesen, Orden und Rekord ist weg", "ALLE", "AUFGEZOGEN", "GEFANGEN", "SHINY", "nichts mit diesem Filter", "PLATZ", "NUMMER", "LEVEL", "KUEHN", "ROBUST", "FLINK", "ZAEH", "EIFRIG", "RUHIG", "HEUTE", "%u/%u heute", "heute gepflegt", "gut genaehrt", "sauber", "gluecklich", "ausgeruht", "TYPEN", "RICHTIG %u", "SEHR EFFEKTIV GEGEN", "ZEIT", "FREUDE +%u", "IN DIE BOX", "EMPFANGE SPRITES", "%u Dateien", "danach geht es weiter", "FORM WAEHLEN", "MINUTEN PRO LEVEL", "? ZUFALL ?", "ABSCHIEDSLEVEL", "EIN LEBEN: %s", "SPIEL", "EIER: NEUE ZUERST", "GESCHLUEPFT",
    "JUKEBOX", "ARENALEITER", "TRAINERKAMPF", "WILDKAMPF", "SIEG", "TITELBILD", "ALABASTIA", "LAVANDIA", "POKEMON-CENTER", "ROUTE 1", "Bruete ein Ei aus", "Gewinne einen Orden", "Gewinne %u Orden", "Verabschiede ein Wesen", "%u-Tage-Serie", "Fange ein wildes Pokemon", "Ton aus: siehe Einstellungen", "NEUES LIED: %s", "tippen: abspielen / stop", "SCHRITTE: AN", "SCHRITTE: AUS", "%u SCHRITTE!",
    "TEAM", "WELT", "STADT", "ARENA", "KAMPFTURM", "HOEHLEN RAID", "EXPEDITION",
    "MARKT", "CAFE", "PARK", "CENTER", "MUENZEN %lu", "REVANCHE", "-30%", "ANGELN",
    "KUESTE", "WALD", "VULKAN", "RUINEN", "SENDEN", "ABHOLEN",
    "SCHARF", "TROCKEN", "SUESS", "BITTER", "SAUER",
    "PFLEGE", "GRATIS", "SCHNELL", "MEHR...", "OBEN",
    "EBENE %u", "FORDERN", "STUFE %u/3", "BOSS FANGEN", "WERFEN", "ZIEHEN!", "MUENZEN +%lu" },
  // ---------------- IT ----------------
  {
    "Si evolve!", "Gnam gnam!", "Gli piace!", "Ha fame!", "Vuole un bagno!",
    "Esausto...", "Triste...", "Un po' cicciotto...", "E' SHINY!!", "E' felice",
    "GRAZIE! Addio", "E' scappato...", "Ciao! Saluta",
    "UOVO", "Uovo leggendario!?", "Uovo raro!", "Tocca l'uovo...", "Si muove!", "Ci siamo quasi!",
    "POKEDEX %u/%u",
    "%s%s Lv.%u",
    "Liberare %s?", "SI", "NO",
    "%u COLPI", "FORZA +%u", "NUOVO RECORD!", "RECORD: %u", "COLPISCI VELOCE!",
    "PUNTI: %u", "Che gioia!", "+felicita",
    "IMPOSTA ORA", "ORA", "MIN", "scorri su: annulla", "Lingua",
    "MEDAGLIA!", "GRANDE!", "SERIE %u GIORNI!",
    "SERIE %u  rec %u", "LEG", "BACCA ???", "BACCA ROSSA", "BACCA BLU", "BACCA VERDE",
    "%s   ETA %lud", "tocca il nome: rinomina",
    "LOTTA", "ATT", "DIF", "VEL", "PES", "ALLENA FORZA",
    "MEDAGLIE %d/%d", "tocca: indietro",
    "NOME:", "tocca per tornare",
    "CIB", "GIO", "ENE", "IGI",
    "REC %u",
    "PROGRESSI", "Lv.%u", "%u min per Lv.%u", "EVOLUZIONE", "Forma finale",
    "Pronto a evolvere!", "Tutto a 40 per evolvere",
    "Evolve tra %u liv.", "Disattenzioni: %u",
    "AUD ON", "AUD OFF",
    "EVOLVI", "%s vuole dirti qualcosa...", "%s si sente abbandonato...",
    "Evolvere?", "Mantieni forma", "Salutare?", "Addio", "Restare insieme",
    "Scegli l'iniziale",
    "Senza sprite", "Caricali sulla SD",
    "PS", "IV %u",
    "MENU", "IMPOSTAZIONI", "CHIUDI", "SQUADRA %u/6", "SQUADRA", "- vuoto -", "%s entra in squadra!", "Squadra piena: chi sostituire?", "Lasciarlo andare",
    "STATS", "ALLENAMENTO", "FORZA", "VELOCITA", "DIFESA", "Sale da sola se sta bene",
    "MOSSE", "- vuoto -", "Scegli una mossa", "Tocca per cambiare", "POT %u", "STATO",
    "%s vuole imparare", "Non imparare",
    "%s usa %s", "Superefficace!", "Non molto efficace...", "Nessun effetto...",
    "%s ha mancato!", "Brutto colpo!", "%s e\' esausto!", "Si e ferito!",
    "%s: %s", "PARALISI", "SCOTTATURA", "VELENO", "ADDORMENTATO", "CONGELATO", "CONFUSIONE",
    "Hai vinto!", "Hai perso...",
    "%s manda %s", "Vai, %s!", "PALESTRE", "MEDAGLIE %u/8", "ALLENATORE", "VELOCITA +%u", "tocca: cambia avatar", "%u in totale", "NORMALE", "DIFFICILE", "SCELTI %u/%u", "LOTTA", "BLOCCATO", "POKEMON", "%s sconfitto!", "NUOVA MEDAGLIA!", "VOL %u", "BOX %u/%u", "scambia con %s: scegli", "BOX", "RIPORTA", "solo con un uovo", "LOTTA LAN", "CREA", "ENTRA", "ricerca...", "pronto!", "versione diversa", "crea o entra", "rivale: %u mons", "il rivale se n' e andato", "in attesa del rivale...", "ANCORA", "FUGGI", "da quale regione viene l uovo", "%s +%u", "non puo allenarsi oltre", "SCEGLI LA REGIONE", "RITIRARE", "Ritirarla adesso?", "il prossimo evolve un giorno dopo", "evolve un giorno dopo",
   "MANCA PACK", "LIBERA", "via per sempre", "AL GRUPPO", "non entrera nel gruppo",
    "ZAINO", "ZAINO VUOTO", "ESPLORA", "Appare un %s selvatico!", "%s e fuggito!",
    "Sei riuscito a fuggire!", "Non sei riuscito a fuggire!", "Lanci una %s", "%s catturato!", "Si e liberato!",
    "Usi %s", "Nessun effetto", "Trovi %s!", "RENDI ATTIVO", "IN ALLEVAMENTO", "LUCE %u", "AZZERA", "Cancellare tutto?", "ogni creatura, medaglia e record va perso", "TUTTI", "ALLEVATI", "CATTURATI", "SHINY", "nulla con questo filtro", "POSTO", "NUMERO", "LIVELLO", "AUDACE", "SOLIDO", "LESTO", "TENACE", "ARDITO", "CALMO", "OGGI", "%u/%u oggi", "curato oggi", "ben nutrito", "pulito", "contento", "riposato", "TIPI", "GIUSTE %u", "SUPEREFFICACE CONTRO", "TEMPO", "GIOIA +%u", "NEL BOX", "RICEZIONE SPRITE", "%u file", "il gioco riprende alla fine", "SCEGLI FORMA", "MINUTI PER LIVELLO", "? CASUALE ?", "LIVELLO DI ADDIO", "UNA VITA: %s", "PARTITA", "UOVA: PRIMA I NUOVI", "SCHIUSI",
    "JUKEBOX", "CAPOPALESTRA", "LOTTA ALLENATORE", "LOTTA SELVATICA", "VITTORIA", "SCHERMO TITOLO", "BIANCAVILLA", "LAVANDONIA", "CENTRO POKEMON", "PERCORSO 1", "Fai schiudere un uovo", "Vinci una medaglia", "Vinci %u medaglie", "Saluta un compagno", "Serie di %u giorni", "Cattura un Pokemon selvatico", "Audio spento: vedi Impostazioni", "NUOVO BRANO: %s", "tocca: play / stop", "PASSI: SI", "PASSI: NO", "%u PASSI!",
    "SQUADRA", "MONDO", "CITTA", "ARENA", "TORRE LOTTA", "TANA RAID", "SPEDIZIONE",
    "MARKET", "CAFE", "PARCO", "CENTRO", "MONETE %lu", "RIVINCITA", "-30%", "PESCA",
    "COSTA", "FORESTA", "VULCANO", "ROVINE", "INVIA", "RITIRA",
    "PICCANTE", "SECCO", "DOLCE", "AMARO", "ASPRO",
    "CURA EXTRA", "GRATIS", "RAPIDO", "ALTRO...", "SOPRA",
    "PIANO %u", "SFIDA", "FASE %u/3", "CATTURA BOSS", "LANCIA", "TIRA ORA!", "MONETE +%lu" },
  // ---------------- PT ----------------
  {
    "Evoluindo!", "Nham nham!", "Ele gosta!", "Esta com fome!", "Precisa de banho!",
    "Exausto...", "Triste...", "Um pouco gordinho...", "E SHINY!!", "Esta feliz",
    "OBRIGADO! Adeus", "Fugiu...", "Tchau! Acena",
    "OVO", "Ovo lendario!?", "Ovo raro!", "Toque no ovo...", "Mexe-se!", "Quase la!",
    "POKEDEX %u/%u",
    "%s%s Niv.%u",
    "Soltar %s?", "SIM", "NAO",
    "%u GOLPES", "FORCA +%u", "NOVO RECORDE!", "RECORDE: %u", "BATA RAPIDO!",
    "PONTOS: %u", "Que alegria!", "+alegria",
    "AJUSTAR HORA", "HORA", "MIN", "deslize cima: cancelar", "Idioma",
    "MEDALHA!", "OTIMO!", "%u DIAS SEGUIDOS!",
    "SEQ %u  rec %u", "LACO", "BAGA ???", "BAGA VERMELHA", "BAGA AZUL", "BAGA VERDE",
    "%s   IDADE %lud", "toque no nome: renomear",
    "COMBATE", "ATQ", "DEF", "VEL", "PES", "TREINAR FORCA",
    "MEDALHAS %d/%d", "toque: voltar",
    "NOME:", "toque para voltar",
    "COM", "ALE", "ENE", "HIG",
    "REC %u",
    "PROGRESSO", "Niv.%u", "%u min para Niv.%u", "EVOLUCAO", "Forma final",
    "Pronto a evoluir!", "Tudo a 40 para evoluir",
    "Evolui em %u niv.", "Descuidos: %u",
    "SOM ON", "SOM OFF",
    "EVOLUIR", "%s quer dizer-te algo...", "%s sente-se abandonado...",
    "Evoluir?", "Manter forma", "Despedir?", "Adeus", "Ficar juntos",
    "Escolhe o inicial",
    "Sem sprites", "Carrega-os no SD",
    "PS", "IV %u",
    "MENU", "AJUSTES", "FECHAR", "EQUIPA %u/6", "EQUIPA", "- vazio -", "%s junta-se a equipa!", "Equipa cheia: quem substituir?", "Deixa-lo ir",
    "STATS", "TREINO", "FORCA", "VELOCIDADE", "DEFESA", "Sobe sozinha se estiver bem",
    "GOLPES", "- vazio -", "Escolhe um golpe", "Toca para mudar", "POT %u", "ESTADO",
    "%s quer aprender", "Nao aprender",
    "%s usa %s", "Super eficaz!", "Pouco eficaz...", "Nao teve efeito...",
    "%s falhou!", "Acerto critico!", "%s desmaiou!", "Feriu-se!",
    "%s: %s", "PARALISIA", "QUEIMADURA", "VENENO", "A DORMIR", "CONGELADO", "CONFUSAO",
    "Ganhaste!", "Perdeste...",
    "%s envia %s", "Vai, %s!", "GINASIOS", "MEDALHAS %u/8", "TREINADOR", "VELOCIDADE +%u", "toca: mudar avatar", "%u no total", "NORMAL", "DIFICIL", "ESCOLHIDOS %u/%u", "LUTAR", "BLOQUEADO", "POKEMON", "%s derrotado!", "NOVA MEDALHA!", "VOL %u", "CAIXA %u/%u", "trocar com %s: escolhe", "CAIXA", "TRAZER", "so com um ovo", "COMBATE LAN", "CRIAR", "ENTRAR", "a procurar...", "pronto!", "versao diferente", "criar ou entrar", "rival: %u mons", "o rival saiu", "a esperar pelo rival...", "OUTRA VEZ", "FUGIR", "de que regiao vem o ovo", "%s +%u", "ja nao pode treinar mais", "ESCOLHE A REGIAO", "REFORMAR", "Reformar agora?", "o proximo evolui um dia depois", "evolui um dia depois",
   "FALTA PACK", "SOLTAR", "vai para sempre", "A EQUIPA", "nao entrara na equipa",
    "MOCHILA", "MOCHILA VAZIA", "EXPLORAR", "Um %s selvagem aparece!", "%s fugiu!",
    "Conseguiste fugir!", "Nao conseguiste fugir!", "Lancas uma %s", "%s capturado!", "Escapou!",
    "Usas %s", "Sem efeito", "Encontras %s!", "TORNAR ATIVO", "A CRIAR", "LUZ %u", "REINICIAR", "Apagar tudo?", "cada criatura, medalha e record perde-se", "TODOS", "CRIADOS", "CAPTURADOS", "SHINY", "nada com este filtro", "LUGAR", "NUMERO", "NIVEL", "AUDAZ", "FIRME", "AGIL", "RIJO", "ANIMADO", "CALMO", "HOJE", "%u/%u hoje", "cuidado hoje", "bem alimentado", "limpo", "contente", "descansado", "TIPOS", "ACERTOS %u", "SUPEREFICAZ CONTRA", "TEMPO", "ANIMO +%u", "PARA A CAIXA", "A RECEBER SPRITES", "%u ficheiros", "o jogo volta no fim", "ESCOLHE A FORMA", "MINUTOS POR NIVEL", "? ALEATORIO ?", "NIVEL DE DESPEDIDA", "UMA VIDA: %s", "JOGO", "OVOS: NOVOS PRIMEIRO", "ECLODIDOS",
    "MUSICA", "LIDER DE GINASIO", "BATALHA TREINADOR", "BATALHA SELVAGEM", "VITORIA", "TELA DE TITULO", "PALLET", "LAVENDER", "CENTRO POKEMON", "ROTA 1", "Choque um ovo", "Ganhe uma insignia", "Ganhe %u insignias", "Despeca-se de um parceiro", "%u dias seguidos", "Capture um Pokemon selvagem", "Som desligado: veja Ajustes", "MUSICA NOVA: %s", "toque: tocar / parar", "PASSOS: SIM", "PASSOS: NAO", "%u PASSOS!",
    "EQUIPA", "MUNDO", "CIDADE", "ARENA", "TORRE BATALHA", "COVIL RAID", "EXPEDICAO",
    "LOJA", "CAFE", "PARQUE", "CENTRO", "MOEDAS %lu", "DESFORRA", "-30%", "PESCA",
    "COSTA", "FLORESTA", "VULCAO", "RUINAS", "ENVIAR", "RECOLHER",
    "PICANTE", "SECO", "DOCE", "AMARGO", "AZEDO",
    "CUIDADO EXTRA", "GRATIS", "RAPIDO", "MAIS...", "TOPO",
    "ANDAR %u", "DESAFIAR", "FASE %u/3", "CAPTURAR CHEFE", "LANCAR", "PUXA JA!", "MOEDAS +%lu" },
  // ---------------- NL ----------------
  {
    "Evolueert!", "Mmm lekker!", "Hij vindt het lekker!", "Hij heeft honger!", "Wil in bad!",
    "Uitgeput...", "Hij is verdrietig...", "Een beetje mollig...", "Hij is SHINY!!", "Hij is blij",
    "BEDANKT! Vaarwel", "Hij is weggelopen...", "Doei! Zwaait gedag...",
    "EI", "Legendarisch ei!?", "Zeldzaam ei!", "Tik op het ei...", "Het beweegt!", "Bijna zover!",
    "POKEDEX %u/%u",
    "%s%s Lv.%u",
    "%s laten gaan?", "JA", "NEE",
    "%u TREFFERS", "KRACHT +%u", "NIEUW RECORD!", "BEST: %u", "SLA SNEL!",
    "SCORE: %u", "Zo leuk!", "+geluk",
    "TIJD INSTELLEN", "UUR", "MIN", "veeg omhoog: annuleer", "Taal",
    "MEDAILLE!", "GEWELDIG!", "%u DAGEN OP RIJ!",
    "REEKS %u  best %u", "BAND", "BES ???", "RODE BES", "BLAUWE BES", "GROENE BES",
    "%s   LEEFTIJD %lud", "tik op naam: hernoem",
    "GEVECHT", "ATK", "DEF", "SNL", "GEW", "KRACHT TRAINEN",
    "MEDAILLES %d/%d", "tik: terug",
    "NAAM:", "tik om terug te gaan",
    "ETEN", "PRET", "ENE", "HYG",
    "BEST %u",
    "VOORTGANG", "Lv.%u", "%u min tot Lv.%u", "EVOLUTIE", "Eindvorm",
    "Klaar om te evolueren!", "Alles >=40 om te evolueren",
    "Evolueert over %u lv.", "Foutjes: %u",
    "GELUID AAN", "GELUID UIT",
    "EVOLUEER!", "%s wil je iets vertellen...", "%s voelt zich verlaten...",
    "Evolueren?", "Vorm houden", "Afscheid nemen?", "Vaarwel", "Samen blijven",
    "Kies je starter",
    "Geen sprites", "Zet ze op de SD",
    "HP", "IV %u",
    "MENU", "INSTELLINGEN", "SLUITEN", "TEAM %u/6", "TEAM", "- leeg -", "%s komt in het team!", "Team vol: wie vervangen?", "Laat hem gaan",
    "STATS", "TRAINING", "KRACHT", "SNELHEID", "VERDEDIGING", "Groeit vanzelf bij een goed humeur",
    "AANVALLEN", "- leeg -", "Kies een aanval", "Tik op een plek om te wisselen", "KRC %u", "STATUS",
    "%s wil leren", "Niet leren",
    "%s gebruikt %s", "Zeer effectief!", "Niet zo effectief...", "Het had geen effect...",
    "%s miste!", "Voltreffer!", "%s is verslagen!", "Hij bezeert zichzelf!",
    "%s: %s", "VERLAMD", "VERBRAND", "VERGIFTIGD", "SLAPEND", "BEVROREN", "VERWARD",
    "Gewonnen!", "Verloren...",
    "%s stuurt %s", "Ga, %s!", "ARENA'S", "BADGES %u/8", "TRAINER",
 "SNELHEID +%u", "tik: wissel avatar", "%u verdiend", "MAKKELIJK", "MOEILIJK", "GEKOZEN %u/%u", "VECHT", "GESLOTEN", "POKEMON", "%s verslagen!", "NIEUWE BADGE!", "VOL %u", "BOX %u/%u", "wissel met %s: kies een plek", "BOX", "TERUGHALEN", "alleen met een ei", "LAN GEVECHT", "HOST", "DOE MEE", "zoeken...", "klaar!", "andere versie", "host of doe mee", "rivaal: %u mons", "de rivaal is weg", "wachten op de rivaal...", "OPNIEUW", "VLUCHT", "waar dit ei vandaan komt", "%s +%u", "kan niet verder trainen", "KIES EEN REGIO", "PENSIOEN", "Nu met pensioen?", "de volgende evolueert een dag later", "evolueert een dag later",
   "PACK ONTBREEKT", "LAAT GAAN", "voorgoed weg", "NAAR TEAM", "komt niet in je team",
    "TAS", "TAS LEEG", "VERKEN", "Een wilde %s verschijnt!", "%s is gevlucht!",
    "Je bent ontsnapt!", "Ontsnappen mislukt!", "Je gooit een %s", "%s gevangen!", "Hij brak los!",
    "%s gebruikt", "Geen effect", "%s gevonden!", "ACTIEF MAKEN", "WORDT OPGEVOED", "LICHT %u", "RESET SPEL", "Alles wissen?", "elk wezen, badge en record is weg", "ALLES", "OPGEVOED", "GEVANGEN", "SHINY", "niets past bij dit filter", "PLEK", "NUMMER", "LEVEL", "DAPPER", "STEVIG", "VLUG", "TAAI", "IJVERIG", "KALM", "VANDAAG", "%u/%u vandaag", "vandaag verzorgd", "goed gevoed", "schoon", "blij", "uitgerust", "TYPES", "GOED %u", "ZEER EFFECTIEF TEGEN", "TIJD", "PRET +%u", "NAAR BOX", "SPRITES ONTVANGEN", "%u bestanden", "het spel gaat verder als het klaar is", "KIES VORM", "MINUTEN PER LEVEL", "? WILLEKEURIG ?", "AFSCHEIDSLEVEL", "EEN LEVEN: %s", "SPEL", "EIEREN: NIEUWE EERST", "UITGEKOMEN",
    "JUKEBOX", "GYMLEIDER", "TRAINERGEVECHT", "WILD GEVECHT", "OVERWINNING", "TITELSCHERM", "PALLET TOWN", "LAVENDER TOWN", "POKEMON CENTER", "ROUTE 1", "Broed een ei uit", "Win een badge", "Win %u badges", "Neem afscheid van een maatje", "%u dagen reeks", "Vang een wilde Pokemon", "Geluid uit: zie Instellingen", "NIEUW LIED: %s", "tik: speel / stop", "STAPPEN: AAN", "STAPPEN: UIT", "%u STAPPEN!",
    "TEAM", "WERELD", "STAD", "ARENA", "GEVECHTSTOREN", "HOL RAID", "EXPEDITIE",
    "WINKEL", "CAFE", "PARK", "CENTRUM", "MUNTEN %lu", "REMATCH", "-30%", "VISSEN",
    "KUST", "BOS", "VULKAAN", "RUINES", "STUREN", "OPHALEN",
    "PITTIG", "DROOG", "ZOET", "BITTER", "ZUUR",
    "ZUSTERZORG", "GRATIS", "SNEL", "MEER...", "BOVEN",
    "ETAGE %u", "UITDAGEN", "FASE %u/3", "VANG BAAS", "UITGOOIEN", "HAAL OP!", "MUNTEN +%lu" },
};

// Nombres de medalla en sus tres longitudes [idioma][medalla].
static const char *const MED_NAME[LANG_COUNT][MED_COUNT] = {
  { "Nv.10", "Nv.25", "Nv.50", "BAYA", "RACHA 7", "VINCULO", "FORMA TOPE", "EN FORMA" },
  { "Lv.10", "Lv.25", "Lv.50", "BERRY", "7 STREAK", "BOND", "TOP FORM", "IN SHAPE" },
  { "Niv.10", "Niv.25", "Niv.50", "BAIE", "SERIE 7", "LIEN", "FORME MAX", "EN FORME" },
  { "Lv.10", "Lv.25", "Lv.50", "BEERE", "7 SERIE", "BINDUNG", "ENDFORM", "FIT" },
  { "Lv.10", "Lv.25", "Lv.50", "BACCA", "SERIE 7", "LEGAME", "FORMA MAX", "IN FORMA" },
  { "Niv.10", "Niv.25", "Niv.50", "BAGA", "SEQ 7", "LACO", "FORMA MAX", "EM FORMA" },
  { "Lv.10", "Lv.25", "Lv.50", "BES", "7 DAGEN", "BAND", "TOPVORM", "FIT" },
};
static const char *const MED_LBL[LANG_COUNT][MED_COUNT] = {
  { "Nv10", "Nv25", "Nv50", "BAYA", "7DIAS", "VINC", "TOPE", "SANO" },
  { "Lv10", "Lv25", "Lv50", "BERRY", "7DAYS", "BOND", "TOP", "FIT" },
  { "Niv10", "Niv25", "Niv50", "BAIE", "7JRS", "LIEN", "MAX", "FORME" },
  { "Lv10", "Lv25", "Lv50", "BEERE", "7TAGE", "BND", "END", "FIT" },
  { "Lv10", "Lv25", "Lv50", "BACCA", "7GG", "LEG", "MAX", "FIT" },
  { "Niv10", "Niv25", "Niv50", "BAGA", "7DIAS", "LACO", "MAX", "FIT" },
  { "Lv10", "Lv25", "Lv50", "BES", "7DAG", "BAND", "TOP", "FIT" },
};
static const char *const MED_DSC[LANG_COUNT][MED_COUNT] = {
  { "NIVEL 10", "NIVEL 25", "NIVEL 50", "BAYA HALLADA",
    "RACHA 7 DIAS", "VINCULO MAX", "FORMA FINAL", "EN FORMA" },
  { "LEVEL 10", "LEVEL 25", "LEVEL 50", "BERRY FOUND",
    "7 DAY STREAK", "MAX BOND", "FINAL FORM", "IN SHAPE" },
  { "NIVEAU 10", "NIVEAU 25", "NIVEAU 50", "BAIE TROUVEE",
    "SERIE 7 JOURS", "LIEN MAX", "FORME FINALE", "EN FORME" },
  { "LEVEL 10", "LEVEL 25", "LEVEL 50", "BEERE GEFUNDEN",
    "7 TAGE SERIE", "MAX BINDUNG", "ENDFORM", "FIT" },
  { "LIVELLO 10", "LIVELLO 25", "LIVELLO 50", "BACCA TROVATA",
    "SERIE 7 GIORNI", "LEGAME MAX", "FORMA FINALE", "IN FORMA" },
  { "NIVEL 10", "NIVEL 25", "NIVEL 50", "BAGA ACHADA",
    "SEQ 7 DIAS", "LACO MAX", "FORMA FINAL", "EM FORMA" },
  { "LEVEL 10", "LEVEL 25", "LEVEL 50", "BES GEVONDEN",
    "7 DAGEN OP RIJ", "MAX BAND", "EINDVORM", "IN VORM" },
};

static const char *const TYPE_NAME_TBL[LANG_COUNT][TYPE_COUNT] = {
  { "NORMAL", "FUEGO", "AGUA", "ELECTRICO", "PLANTA", "HIELO", "LUCHA", "VENENO", "TIERRA", "VOLADOR", "PSIQUICO", "BICHO", "ROCA", "FANTASMA", "DRAGON", "SINIESTRO", "ACERO", "HADA" },
  { "NORMAL", "FIRE", "WATER", "ELECTRIC", "GRASS", "ICE", "FIGHTING", "POISON", "GROUND", "FLYING", "PSYCHIC", "BUG", "ROCK", "GHOST", "DRAGON", "DARK", "STEEL", "FAIRY" },
  { "NORMAL", "FEU", "EAU", "ELECTRIK", "PLANTE", "GLACE", "COMBAT", "POISON", "SOL", "VOL", "PSY", "INSECTE", "ROCHE", "SPECTRE", "DRAGON", "TENEBRES", "ACIER", "FEE" },
  { "NORMAL", "FEUER", "WASSER", "ELEKTRO", "PFLANZE", "EIS", "KAMPF", "GIFT", "BODEN", "FLUG", "PSYCHO", "KAEFER", "GESTEIN", "GEIST", "DRACHE", "UNLICHT", "STAHL", "FEE" },
  { "NORMALE", "FUOCO", "ACQUA", "ELETTRO", "ERBA", "GHIACCIO", "LOTTA", "VELENO", "TERRA", "VOLANTE", "PSICO", "COLEOTTERO", "ROCCIA", "SPETTRO", "DRAGO", "BUIO", "ACCIAIO", "FOLLETTO" },
  { "NORMAL", "FOGO", "AGUA", "ELETRICO", "PLANTA", "GELO", "LUTADOR", "VENENOSO", "TERRA", "VOADOR", "PSIQUICO", "INSETO", "PEDRA", "FANTASMA", "DRAGAO", "SOMBRIO", "ACO", "FADA" },
  { "NORMAAL", "VUUR", "WATER", "ELEKTRO", "GRAS", "IJS", "VECHT", "GIF", "GROND", "VLIEG", "PSYCHISCH", "INSECT", "STEEN", "SPOOK", "DRAAK", "DUISTER", "STAAL", "FEE" },
};

static const char *const ITEM_NAME_TBL[LANG_COUNT][ITEM_COUNT] = {
  { "-", "POKE BALL", "SUPER BALL", "ULTRA BALL", "MASTER BALL", "POCION", "SUPERPOCION", "HIPERPOCION", "CURA TOTAL", "PROTEINA", "HIERRO", "CARBURANTE" },
  { "-", "POKE BALL", "GREAT BALL", "ULTRA BALL", "MASTER BALL", "POTION", "SUPER POTION", "HYPER POTION", "FULL HEAL", "PROTEIN", "IRON", "CARBOS" },
  { "-", "POKE BALL", "SUPER BALL", "HYPER BALL", "MASTER BALL", "POTION", "SUPER POTION", "HYPER POTION", "TOTAL SOIN", "PROTEINE", "FER", "CARBONE" },
  { "-", "POKEBALL", "SUPERBALL", "HYPERBALL", "MEISTERBALL", "TRANK", "SUPERTRANK", "HYPERTRANK", "HYPERHEILER", "PROTEIN", "EISEN", "CARBON" },
  { "-", "POKE BALL", "MEGA BALL", "ULTRA BALL", "MASTER BALL", "POZIONE", "SUPERPOZIONE", "IPERPOZIONE", "CURA TOTALE", "PROTEINA", "FERRO", "CARBURANTE" },
  { "-", "POKE BOLA", "GRANDE BOLA", "ULTRA BOLA", "BOLA MESTRA", "POCAO", "SUPERPOCAO", "HIPERPOCAO", "CURA TOTAL", "PROTEINA", "FERRO", "CARBOIDRATO" },
  { "-", "POKE BALL", "SUPER BALL", "ULTRA BALL", "MASTER BALL", "DRANKJE", "SUPERDRANKJE", "HYPERDRANKJE", "VOL HERSTEL", "PROTEINE", "IJZER", "CARBOS" },
};

const char *moveName(uint8_t move) {
  if (move >= MOVE_COUNT) move = MV_NONE;
  return MOVE_NAME_TBL[gLang][move];
}

const char *speciesName(int16_t dex) {
  uint8_t l = gEnglishSpeciesNames ? (uint8_t)LANG_EN
            : (gLang < LANG_COUNT) ? (uint8_t)gLang : (uint8_t)LANG_DEFAULT;
  if (dex < 1 || dex > DEX_COUNT) return "?";
  return SPECIES_NAME_TBL[l][dex];
}

const char *petDisplayName(const char *nick, int16_t dex) {
  return (nick && nick[0]) ? nick : speciesName(dex);
}

const char *typeName(uint8_t type) {
  uint8_t l = (gLang < LANG_COUNT) ? (uint8_t)gLang : (uint8_t)LANG_DEFAULT;
  return (type < TYPE_COUNT) ? TYPE_NAME_TBL[l][type] : "?";
}

const char *itemName(uint8_t item) {
  uint8_t l = (gLang < LANG_COUNT) ? (uint8_t)gLang : (uint8_t)LANG_DEFAULT;
  return (item > ITEM_NONE && item < ITEM_COUNT) ? ITEM_NAME_TBL[l][item] : "-";
}

const char *T(StrId id) { return STRINGS[gLang][id]; }
const char *medalName(int i)  { return MED_NAME[gLang][i]; }
const char *medalLabel(int i) { return MED_LBL[gLang][i]; }
const char *medalDesc(int i)  { return MED_DSC[gLang][i]; }

void loadLang() {
  Preferences p;
  p.begin("tamapoke", true);  // solo lectura
  uint8_t v = p.getUChar("lang", LANG_DEFAULT);
  p.end();
  gLang = (v < LANG_COUNT) ? (Lang)v : LANG_DEFAULT;
}

void setLang(Lang l) {
  if (l >= LANG_COUNT) return;
  gLang = l;
  Preferences p;
  p.begin("tamapoke", false);
  p.putUChar("lang", (uint8_t)l);
  p.end();
}

void loadSpeciesLang() {
  Preferences p;
  p.begin("tamapoke", true);
  gEnglishSpeciesNames = p.getUChar("pknen", 0) != 0;
  p.end();
}

void setEnglishSpeciesNames(bool en) {
  gEnglishSpeciesNames = en;
  Preferences p;
  p.begin("tamapoke", false);
  p.putUChar("pknen", en ? 1 : 0);
  p.end();
}
