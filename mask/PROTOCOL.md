# Protocole masque VO₂ ↔ Pi

Le firmware suit le **protocole v1** défini côté Pi dans `dashboard/treadmill_vo2.py`
(PR « VO2 mask dashboard ») et y ajoute des champs que le Pi ignore pour l'instant.

Lien principal : **USB série** (port CDC Espressif, VID 0x303A, le Pi le trouve tout seul).
Lien optionnel : **UDP** (même contenu) vers `pi_host:udp_port` (défaut `eddypi`, 5007 ;
mettre la même valeur que `vo2_udp_port` du Pi). Commandes UDP acceptées sur le port 5008.

Une ligne = un message :

| Début de ligne | Contenu | Lu par le Pi v1 |
|---|---|---|
| `{` | Message de données v1, une fois par seconde | oui |
| `EV {` | Événement JSON : respiration, calibration, séance, marqueur | non (ignoré) |
| `[OK]`, `[ERR]`, `[CONFIG]`, `[STATUS]`, `[HELP]`, `[BOOT]`, `[WIFI]`, `$HELLO`, `$PONG` | Réponses texte, comme le Feather | non |

## Message de données (chaque seconde)

Fenêtre glissante de 30 s, sauf `*_15` (15 s) et `*_now` (dernière seconde). Une valeur
non mesurable est **absente** (pas 0) : `vo2` seulement si `valid`, `vco2`/`rer`/`feco2`
seulement avec le capteur CO₂.

| Champ | Unité | Description |
|---|---|---|
| `v` | | Toujours 1 |
| `seq` | | Compteur |
| `st` | | `warmup` (démarrage, O₂ non calibré), `cal` (calibration ou test en cours), `ok`, `leak` (dernier test d'étanchéité raté), `err` (capteur absent) |
| `msg` | texte | Explication courte en français pour `warmup`, `cal`, `leak`, `err` |
| `leak` | bool | Dernier test d'étanchéité : `true` = étanche, `false` = fuite (absent si jamais fait) |
| `ve` | L/min BTPS | Ventilation |
| `rf` | /min | Fréquence respiratoire |
| `vt` | L BTPS | Volume courant moyen |
| `feo2`, `feco2` | % sec | Fractions expirées moyennes (pondérées par le volume) |
| `vo2`, `vco2` | mL/min STPD | Transformation de Haldane (sans CO₂ : RER supposé `rer` = 0,95, `vco2` absent) |
| `rer` | | VCO₂/VO₂ |
| `vo2kg` | mL/kg/min | Avec `mass` |
| `veq_o2`, `veq_co2` | | VE/VO₂, VE/VCO₂ (seuils SV1/SV2) |
| `vo2_15`, `ve_15`, `rer_15` | | Mêmes valeurs sur 15 s |
| `peak_vo2`, `peak_vo2kg`, `peak_rer` | | Meilleure fenêtre 30 s de la séance |
| `ms`, `valid`, `win` | ms, 0/1, s | Temps du masque, VO₂ exploitable, durée couverte par la fenêtre |
| `sess`, `sess_s` | 0/1, s | Enregistrement local en cours, durée |
| `p`, `t`, `rh` | hPa, °C, % | Conditions du gaz dans la chambre |
| `o2mv` | mV | Tension brute de la cellule O₂ |
| `feo2_now`, `feco2_now` | % | Dernière seconde, sans moyenne |
| `flow` | L/s | Débit moyen de la dernière seconde |
| `breaths`, `mass`, `gas_delay` | | Respirations depuis le démarrage, poids utilisé, décalage gaz/débit (s) |
| `heat` | % | Puissance du chauffage anti-condensation |
| `flags` | texte | `o2_uncal`, `no_co2`, `dp_sat`, `sdp_err`, `no_bme`, `o2_range`, `no_o2`, `cal`, séparés par `\|` |

Exemple :
```
{"v":1,"seq":7,"st":"ok","msg":"","leak":true,"ve":98.2,"rf":40.0,"vt":2.45,"feo2":16.98,"feco2":3.79,"vo2":3200,"vo2kg":45.7,"veq_o2":30.7,"vo2_15":3200,"ve_15":98.2,"peak_vo2":3200,"peak_vo2kg":45.7,"vco2":3000,"rer":0.94,"veq_co2":32.7,"rer_15":0.94,"peak_rer":0.94,"ms":61000,"valid":1,"win":30,"sess":1,"sess_s":45,"p":1000.4,"t":30.8,"rh":93,"o2mv":8.9012,"feo2_now":16.95,"feco2_now":3.81,"flow":1.502,"breaths":412,"mass":83.7,"gas_delay":5,"flags":""}
```
Ce message est vérifié contre `parse_message()` du Pi (voir `make -C mask/test mockcheck`
et `vo2_mock json`).

## Événements (`EV {...}`)

- `EV {"type":"breath","ms":123456,"vt":2.251,"te":0.83,"pk":4.10}` : volume BTPS (L), durée d'expiration (s), débit de pointe (L/s).
- `EV {"type":"cal","what":"o2|co2|zero|flow|leak","ok":true,"auto":false,"msg":"..."}` : résultat de calibration ou du test d'étanchéité.
- `EV {"type":"cal","what":"flow_stroke","n":3,"vol_l":2.9312}` : chaque coup de seringue.
- `EV {"type":"session","event":"start","why":"auto|command","file":"vo2_00012.csv"}`
- `EV {"type":"session","event":"stop","why":"idle|command","file":"...","dur_s":1820,"peak_vo2":4120,"peak_vo2kg":49.22,"peak_rer":1.142,"peak_ve":148.3}`
- `EV {"type":"mark","ms":...,"text":"palier 14 km/h"}`

## Commandes (Pi → masque)

Texte terminé par `\n`, insensible à la casse. Mêmes commandes en USB, UDP et sur la page
web (`/api/cmd?c=...`).

| Commande | Effet |
|---|---|
| `CAL_O2` | = `cal o2` : O₂ à l'air ambiant, 10 s, masque retiré et chambre rincée |
| `LEAK_TEST` | = `cal leak` : test d'étanchéité en pression positive (ci-dessous) |
| `PING` | Répond `$PONG,<version>` ; compte comme signe de vie du Pi |
| `hello` | Répond `$HELLO,<version>` |
| `time <epoch>`, `mass <kg>` | Heure Unix (en-tête des CSV), poids |
| `set <clé> <valeur>`, `get [clé]`, `cfg_dump` | Réglages, réponse `[CONFIG] clé=valeur` |
| `zero`, `cal co2 [ref]`, `cal flow <L>`, `cal flow end`, `cal flow cancel` | Autres calibrations |
| `start`, `stop`, `mark [texte]` | Enregistrement local |
| `status`, `sessions`, `rm <fichier>`, `wifi <ssid> <pass>`, `reboot`, `help` | Divers |

Sans aucune commande du Pi pendant 60 s, le Wi-Fi (réglage `wifi=2`) démarre pour la page
autonome : le Pi devrait envoyer `PING` toutes les 10 s.

### Test d'étanchéité (`LEAK_TEST`)

Le capteur de débit ne voit que l'expiration, donc le test se fait en **pression positive**
avec le baromètre de la chambre :

1. boucher la sortie de la chambre de mélange (bouchon ou main) ;
2. souffler doucement dans le masque jusqu'à ce qu'il gonfle légèrement (> 1,5 hPa) ;
3. retenir sa respiration, glotte fermée, sans pousser, pendant 3 s.

Masque, tuyau et chambre forment alors un volume fermé : si au moins 75 % de la surpression
tient 3 s, `leak` passe à `true`. Ce test voit aussi les fuites aux raccords du tuyau.
Le texte affiché par le Pi pour ce test devrait donc être « Bouche la sortie de la chambre,
souffle doucement puis retiens ta respiration 3 s » (au lieu de « Bouche les entrées d'air
et inspire 5 s »).
