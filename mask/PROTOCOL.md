# Protocole masque VO₂ ↔ Pi

Lien principal : **USB série** (`/dev/ttyACM*`, 115200 bauds ignorés par l'USB CDC).
Lien optionnel : **UDP** (même contenu) vers `pi_host:udp_port` (défaut `eddypi`, 5007) ;
commandes UDP acceptées sur le port 5008 du masque, la réponse revient à l'expéditeur.

Une ligne = un message. Une ligne qui commence par `{` est un objet JSON ; les autres sont
des réponses texte aux commandes (`[OK]`, `[ERR]`, `[CONFIG] clé=valeur`, `[STATUS]`,
`[HELP]`, `[BOOT]`, `[WIFI]`, `$HELLO,<version>`), comme le firmware du Feather.

## Messages JSON

### `vo2` (chaque seconde)

Valeurs sur une fenêtre glissante de 30 s, sauf `*_15` (15 s) et `*_now` (dernière seconde).

| Champ | Unité | Description |
|---|---|---|
| `seq`, `ms` | | Compteur, temps depuis le démarrage du masque |
| `sess`, `sess_s` | 0/1, s | Enregistrement en cours, durée |
| `valid` | 0/1 | 1 si VO₂ est exploitable (O₂ calibré, VE > 2 L/min, FeO₂ plausible) |
| `win` | s | Durée réellement couverte par la fenêtre (< 30 au démarrage) |
| `ve` | L/min BTPS | Ventilation |
| `vt` | L BTPS | Volume courant moyen |
| `rf` | /min | Fréquence respiratoire |
| `feo2`, `feco2` | fraction sèche | Fractions expirées moyennes (pondérées par le volume) |
| `vo2`, `vco2` | mL/min STPD | Transformation de Haldane |
| `rer` | | VCO₂/VO₂ (égal à `rer` supposé si `no_co2`) |
| `vo2kg` | mL/kg/min | Avec `mass` |
| `veq_o2`, `veq_co2` | | Équivalents ventilatoires VE/VO₂, VE/VCO₂ (pour SV1/SV2) |
| `vo2_15`, `ve_15`, `rer_15` | | Mêmes valeurs sur 15 s |
| `peak_vo2`, `peak_vo2kg`, `peak_rer` | | Meilleure fenêtre 30 s de la séance |
| `p`, `t`, `rh` | hPa, °C, % | Conditions du gaz dans la chambre |
| `o2mv` | mV | Tension brute de la cellule O₂ |
| `feo2_now`, `feco2_now` | fraction | Dernière seconde, sans moyenne |
| `flow` | L/s | Débit moyen de la dernière seconde (conditions mesurées) |
| `breaths` | | Respirations depuis le démarrage |
| `mass` | kg | Poids utilisé |
| `gas_delay` | s | Décalage gaz/débit appliqué |
| `flags` | texte | Liste séparée par `\|` : `o2_uncal`, `no_co2`, `dp_sat`, `sdp_err`, `no_bme`, `o2_range`, `no_o2`, `cal` |

### `breath` (fin de chaque expiration)

`{"type":"breath","ms":123456,"vt":2.251,"te":0.83,"pk":4.10}` : volume BTPS (L), durée
d'expiration (s), débit de pointe (L/s).

### `cal` (résultat de calibration)

`{"type":"cal","what":"o2|co2|zero|flow|flow_stroke","ok":true,"auto":false,"msg":"..."}`.
Pendant `cal flow`, chaque coup de seringue donne `{"type":"cal","what":"flow_stroke","n":3,"vol_l":2.9312}`.

### `session`

- `{"type":"session","event":"start","why":"auto|command","file":"vo2_00012.csv"}`
- `{"type":"session","event":"stop","why":"idle|command","file":"...","dur_s":1820,"peak_vo2":4120,"peak_vo2kg":49.22,"peak_rer":1.142,"peak_ve":148.3}`

Démarrage automatique après 10 respirations en 30 s ; arrêt après 2 min sans respiration.

### `mark`

`{"type":"mark","ms":...,"text":"palier 14 km/h"}` (écho de la commande `mark`).

## Commandes (Pi → masque)

Texte terminé par `\n`. Mêmes commandes en USB, UDP et sur la page web (`/api/cmd?c=...`).

| Commande | Effet |
|---|---|
| `hello` | Répond `$HELLO,<version>` ; sert aussi de battement de cœur (sans lui pendant 60 s, le Wi-Fi auto démarre) |
| `time <epoch>` | Heure Unix pour l'en-tête des CSV |
| `mass <kg>` | Poids (envoyer au démarrage depuis Nolio / `treadmill_config.json`) |
| `set <clé> <valeur>` / `get [clé]` / `cfg_dump` | Réglages, réponse `[CONFIG] clé=valeur` |
| `zero`, `cal o2`, `cal co2 [ref]`, `cal flow <L>`, `cal flow end`, `cal flow cancel` | Calibrations |
| `start`, `stop`, `mark [texte]` | Séance |
| `status`, `sessions`, `rm <fichier>`, `wifi <ssid> <pass>`, `reboot`, `help` | Divers |

Suggestion côté Pi (`treadmill_vo2.py`) : au branchement, envoyer `hello`, `time`, `mass` ;
envoyer `start`/`stop`/`mark` avec la séance du tapis ; renvoyer `hello` toutes les 10 s.
