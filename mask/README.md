# Masque VO₂ — firmware XIAO ESP32-S3

Firmware du module de mesure des gaz expirés (option B : chambre de mélange fixée au tapis,
ESP32 branché en USB au Pi). Il mesure le débit expiré, l'O₂ et le CO₂, détecte les
respirations et calcule chaque seconde **VE, VO₂, VCO₂, RER**, puis envoie le tout au Pi
en USB série (une ligne JSON par seconde, **protocole v1** du module Pi `treadmill_vo2.py`,
voir [PROTOCOL.md](PROTOCOL.md)).

- Le calcul VO₂ se fait **dans l'ESP32** : le Pi ne fait que recevoir, enregistrer et afficher.
- Chaque séance est aussi écrite dans la mémoire flash du module (CSV).
- Wi-Fi optionnel : copie UDP vers le Pi et **page web autonome** pour l'iPad quand le Pi est éteint.

> État : code écrit et testé sur PC (calculs + compilation avec en-têtes simulés).
> **Pas encore compilé avec la vraie chaîne ESP32 ni essayé sur le matériel.**

## Arborescence

| Chemin | Rôle |
|---|---|
| `firmware/vo2_mask/vo2_mask.ino` | Tâche capteurs 100 Hz, calibrations, commandes, sessions |
| `firmware/vo2_mask/vo2_core.*` | Toute la physique (Venturi, BTPS/STPD, Haldane, respirations), sans Arduino |
| `firmware/vo2_mask/sensors.*` | Pilotes I²C : SDP810, ADS1115, BME280, SHT40 (ou SHTC3), STC31-C |
| `firmware/vo2_mask/settings.*` | Réglages en mémoire NVS (`set <clé> <valeur>`) |
| `firmware/vo2_mask/logstore.*` | Enregistrements CSV sur LittleFS |
| `firmware/vo2_mask/net.*`, `web_page.h` | Wi-Fi, UDP, mDNS, page web |
| `test/` | Tests des calculs sur PC (`make`) et contrôle de compilation (`make mockcheck`) |
| `tools/vo2_listen.py` | Affiche le flux du masque (USB série ou UDP) pour les essais |

## Câblage

Brochage de la carte capteurs `vo2-pcb` (XIAO soudé sur la carte, dans la chambre au tapis).
Tout est sur un seul bus I²C (3,3 V).

| XIAO ESP32-S3 | Vers |
|---|---|
| 3V3 | VDD de tous les capteurs |
| GND | GND de tous les capteurs, **et borne − de la cellule O₂** |
| D4 (GPIO5) | SDA |
| D5 (GPIO6) | SCL |
| D3 (GPIO4) | ALERT/RDY de l'ADS1115 (câblé, non utilisé : conversion continue) |
| D2 (GPIO3) | Chauffage anti-condensation, MOSFET actif haut, PWM 1 kHz limité à 50 % |

| Capteur | Adresse | Notes |
|---|---|---|
| SDP810-500Pa | 0x25 | Port + côté entrée du Venturi, port − au col |
| ADS1115 | 0x48 | A0 = cellule O₂ +, A1 = cellule O₂ − (reliée à GND), gain ±0,256 V |
| BME280 | 0x76 ou 0x77 | Pression absolue (et T/HR de secours) |
| STC31-C | 0x29 | CO₂ dans l'air 0-40 %, mode faible sensibilité croisée |
| SHT40-AD1B | 0x44 | T/HR du gaz dans la chambre (compensation O₂, CO₂, débit). Un SHTC3 à 0x70 marche aussi |

Le SDP810 et le STC31 n'ont pas de résistances de rappel : il en faut une paire (4,7 kΩ
vers 3,3 V) sur SDA/SCL, ou celles des cartes Adafruit. Le bus tourne à 100 kHz pour
supporter le câble.

## Installation (Arduino IDE)

1. Gestionnaire de cartes : **esp32 par Espressif** (3.x). Carte : **XIAO_ESP32S3**.
2. Outils : *USB CDC On Boot* = **Enabled**, *Partition Scheme* = **8M with spiffs (3MB APP/1.5MB SPIFFS)**.
3. Bibliothèques : **Adafruit BME280 Library**, **Adafruit ADS1X15** (avec leurs dépendances).
4. Ouvrir `mask/firmware/vo2_mask/vo2_mask.ino`, téléverser.
5. Moniteur série : `help` liste les commandes, `status` montre les capteurs détectés.

## Première mise en route

1. `status` : vérifier `sdp=1 ads=1 bme=1 sht=1 stc=1`.
2. `mass 83.7` (le Pi l'enverra ensuite tout seul).
3. **Zéro débit** : fait automatiquement 2 s après le démarrage si l'air est immobile ; sinon `zero`.
4. **O₂** : masque retiré, chambre rincée à l'air de la pièce (quelques coups de seringue ou un
   ventilateur), puis `cal o2` (10 s). À refaire avant chaque test progressif. Au démarrage, le
   module rafraîchit seul la calibration si l'écart avec la précédente est sous 8 % (il ne crée
   jamais la première, pour ne pas calibrer sur de l'air expiré resté dans la chambre).
5. **CO₂** : dehors ou fenêtre ouverte, `cal co2` (référence 0,04 %, 15 s). Comme le recommande
   le guide Sensirion, le zéro est refait seul 35 s après chaque démarrage, s'il ne s'écarte pas
   de plus de 0,3 % du précédent (sinon la chambre contient encore de l'air expiré).
6. **Débit** (une fois, puis tous les quelques mois) : `cal flow 3` puis au moins 5 coups de
   seringue de 3 L **dans le sens de l'expiration**, à des vitesses variées, puis `cal flow end`.
   Le module rejette les coups à plus de 8 % de la médiane et affiche le coefficient de variation.
7. **Étanchéité** (`LEAK_TEST` ou `cal leak`) : sortie de la chambre bouchée, souffler doucement
   jusqu'à gonfler le masque, puis retenir sa respiration 3 s. Détail dans PROTOCOL.md.
8. Contrôle : en régime stable sur le tapis, la VO₂ doit être proche de l'équation ACSM
   (le Pi la calcule avec ta vitesse et ta pente).

Les calibrations sont gardées en mémoire (NVS) et survivent aux redémarrages et aux mises à jour.

## Réglages principaux (`set <clé> <valeur>`)

| Clé | Défaut | Rôle |
|---|---|---|
| `d1`, `d2` | 30, 19 mm | Diamètres entrée et col du Venturi (à aligner sur la pièce imprimée) |
| `kcal` | 1.0 | Coefficient de débit, fixé par `cal flow` |
| `deadband` | 0.15 Pa | En dessous, débit nul (bruit du capteur) |
| `gas_delay` | -1 (auto) | Décalage gaz/débit en s ; auto = `gas_lag` + `chamber_l` / débit |
| `chamber_l`, `gas_lag` | 5.2 L, 3 s | Volume chambre (4,0 L) + tuyau 1,5 m (1,2 L), retard capteurs |
| `co2` | 1 | 0 = pas de STC31, VO₂ calculée avec `rer` supposé (0,95) |
| `mass` | 70 kg | Poids pour mL/kg/min (envoyé par le Pi) |
| `heater_max`, `heater_rh` | 50 %, 80 % | Chauffage : puissance max (0 = arrêt) et humidité visée dans la chambre |
| `auto_o2` | 1 | Rafraîchit O₂ et CO₂ à l'air ambiant au démarrage |
| `wifi` | 2 (auto) | 0 off, 1 toujours, 2 si le Pi ne parle plus depuis 60 s |
| `ssid`, `pass`, `ap_pass`, `pi_host`, `udp_port` | | Wi-Fi (`wifi <ssid> <pass>` en un coup) |

## Page web autonome

Sans réseau configuré, le module crée le point d'accès **VO2-Mask** (mot de passe `ap_pass`,
`vo2max-diy` par défaut). Sur l'iPad : se connecter à ce réseau, ouvrir `http://192.168.4.1/`.
Sur le Wi-Fi de la maison : `http://vo2mask.local/`. La page affiche VO₂, VE, RER, fréquence,
le graphique des 15 dernières minutes, les boutons (démarrer, arrêter, marqueur, calibrations)
et les enregistrements à télécharger en CSV.

## Choix de conception et limites connues

- **Venturi 30/19 mm** : la simulation donne ~300 Pa au pic expiratoire de 7 L/s (effort max,
  ~150 L/min de VE), sous la limite de 500 Pa du SDP810. Un col plus étroit saturerait le capteur
  à l'effort max ; un col plus large perdrait les faibles débits. Le drapeau `dp_sat` signale une saturation.
- Les débits sous ~10 L/min instantanés tombent dans la zone morte : au repos, VE est sous-estimée
  d'environ 1 %. Sans effet à l'effort.
- STC31-C : ±0,2 à 0,5 % de CO₂ absolu selon Sensirion, d'où la calibration à l'air extérieur. Le RER
  reste l'indicateur le moins précis.
- Les fenêtres glissantes de 30 s (et 15 s) suffisent pour un test progressif à paliers d'une minute ;
  la détection des seuils (SV1/SV2) se fera côté Pi à partir des lignes `vo2`.

## Tests

```bash
make -C mask/test            # calculs : 50 vérifications (Venturi, O2, Haldane, chaîne complète simulée)
make -C mask/test mockcheck  # compile tout le croquis contre des en-têtes Arduino simulés
/tmp/vo2_mock json           # deux messages v1 d'exemple, à passer à parse_message() du Pi
```
