# Restauration du Pi sur une carte SD neuve

Remet le capteur de tapis en état sur une carte vierge : système, écran
HyperPixel, tableau de bord, kiosque, parcours, réglages.

> **Utilisé le 15 décembre 2026** sur une carte neuve : écran, kiosque, capteur,
> Wi-Fi et Bluetooth reviennent seuls après redémarrage. Les étapes ont été
> lancées une par une ; `restore_to_pi.sh` n'a pas encore été exécuté d'un trait.
>
> **Ne pas débrancher le Pi pendant son tout premier démarrage** (compter
> 15 minutes) : une coupure à ce moment a laissé la clé SSH vide, et le Pi
> refusait toute connexion.

Le Feather n'est pas concerné : son firmware (v12.2) et ses capteurs restent
tels quels, il suffit de le rebrancher en USB.

## 1. Écrire la carte (Raspberry Pi Imager, sur le PC)

- **Modèle** : Raspberry Pi 3.
- **Système** : Raspberry Pi OS **avec bureau**, version actuelle (Trixie).
  Pas « Legacy » ni Bookworm : le détecteur de cadence demande Python 3.12+.
  Je ne sais pas si l'ancienne carte était en 32 ou 64 bits ; prenez celui
  qu'Imager recommande pour le Pi 3.
- **Réglages** (bouton « Modifier les réglages ») :

| Réglage | Valeur |
|---|---|
| Nom d'hôte | `eddypi` |
| Utilisateur | `eddycg` (les chemins du kiosque en dépendent) |
| Wi-Fi | le réseau de la maison |
| Fuseau horaire | America/Toronto |
| SSH | activé, **authentification par clé publique** : coller le contenu de `~/.ssh/id_ed25519.pub` (du PC) |

## 2. Premier démarrage

1. Carte dans le Pi, HyperPixel monté, Feather branché en USB, alimentation.
   L'écran reste noir ou mal orienté à ce stade : c'est normal, il est
   configuré à l'étape 3.
2. Attendre 3 à 5 minutes (le premier démarrage est long).
3. Sur le PC, dans Git Bash, oublier l'ancienne clé d'hôte puis tester :

```bash
ssh-keygen -R eddypi.local
ssh eddycg@eddypi.local hostname
```

Si `eddypi.local` ne répond pas, utiliser l'adresse IP du Pi (visible dans
l'interface du routeur) partout à la place.

## 3. Lancer la restauration (sur le PC, Git Bash)

```bash
cd "/d/Running/Nouveau dossier/treadmill_dashboard"
bash restore/restore_to_pi.sh
```

Avec une adresse IP : `bash restore/restore_to_pi.sh eddycg@192.168.2.x`

Le script copie le code, les 16 parcours GPX, `treadmill_config.json` et
`strava_config.json`, puis lance sur le Pi `pi_bootstrap.sh` (écran, limite de
température, services audio) et `deploy.sh` (paquets, service, kiosque).
Compter une dizaine de minutes, surtout pour l'installation de Chromium.

Options :

| Option | Effet |
|---|---|
| `--with-history` | copie aussi les anciennes courses gardées sur le PC (jusqu'au 15 novembre 2026, environ 110 Mo) |
| `--wifi-5g` | verrouille le Wi-Fi en 5 GHz (voir « Ceinture cardio ») |
| `--pin-bssid <mac>` | épingle le Wi-Fi sur une borne précise |
| `--no-display` | ne touche pas à la rotation de l'écran |

## 4. Strava (une fois)

Le jeton Strava de l'ancienne carte est perdu, et la copie du PC est périmée.
Il faut réautoriser l'application :

```bash
ssh -t eddycg@eddypi.local python3 treadmill_dashboard/treadmill_strava.py setup
```

Le script redemande le Client ID et le Client Secret : ce sont ceux de
`strava_config.json` (à la racine du projet sur le PC), ou de
<https://www.strava.com/settings/api>. Puis ouvrir l'URL affichée, autoriser,
et coller le `code` de l'adresse de redirection.

## 5. Redémarrer et vérifier

```bash
ssh eddycg@eddypi.local sudo reboot
```

| Contrôle | Attendu | Sinon |
|---|---|---|
| Écran | tableau de bord en paysage 800×480, plein écran | image à l'envers : dans `~/.config/kanshi/config` sur le Pi, remplacer `270` par `90`, puis redémarrer |
| Tactile | le toucher tombe sous le doigt | décalé ou inversé : me le signaler, la rotation du tactile n'est pas vérifiée |
| Barre d'état | USB connecté, `fw v12.2` | `journalctl -u treadmill-server -n 50` |
| Ceinture cardio | nom de la ceinture et bpm | voir ci-dessous |
| Strava | `python3 treadmill_dashboard/treadmill_strava.py status` répond connecté | refaire l'étape 4 |

**Ceinture cardio** : sur le 3B+, le Wi-Fi en 2,4 GHz empêchait la connexion
Bluetooth de la ceinture. Si elle est vue mais refuse de se connecter, relancer
`bash restore/restore_to_pi.sh --wifi-5g`, puis redémarrer. Si le Pi ne revient
plus sur le Wi-Fi ensuite, brancher l'Ethernet ; la commande d'annulation est
affichée par le script.

## 6. Calibration

`treadmill_config.json` sur le PC date du **25 juin 2026**. La calibration
faite depuis sur le Pi (vitesse, points d'inclinaison) est perdue avec la
carte. Après restauration :

- vérifier l'allure affichée contre celle du tapis (`pace_factor` restauré :
  1,01) ;
- refaire les points d'inclinaison dans l'écran de calibration (le fichier de
  juin n'en contient que 4 sur 6 : −3, 0, 6, 12 %).

## Ce qui n'est pas restauré

- Les courses postérieures au 15 novembre 2026 (elles sont sur Strava).
- L'historique anti-répétition des parcours (il repart de zéro).
- Le petit moniteur `~/runmon/` (outil de diagnostic, non nécessaire).
- Raspberry Pi Connect, s'il était utilisé : à reconnecter depuis le bureau.
