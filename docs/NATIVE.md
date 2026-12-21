# Composants natifs NEXORA

Ce document décrit ce qui existe réellement dans le dépôt, les décisions d'architecture et ce qui est volontairement reporté.

## État du dépôt avant ce travail

Le dépôt contenait un profil Archiso (paquets, scripts Bash, unités systemd, `nexora-performance` en Bash) et une CI limitée à des vérifications statiques. Aucun code natif. Python figurait dans la liste de paquets et dans les scripts de vérification.

## Ce qui est implémenté

```text
include/nexora/   errors.h logger.h sysfs.h config.h hardware.h system.h power.h
src/core/common/  errors.c logger.c sysfs.c        accès /proc /sys, journaux, erreurs
src/core/hardware cpu.c memory.c pci.c gpu.c battery.c detection.c
src/core/system/  system_info.c                     os-release, noyau, DMI, châssis
src/core/power/   profiles.c power_manager.c        profils + D-Bus (sd-bus)
src/cli/          main.c hardware.c performance.c   commande `nexora`
tests/unit/       test_common test_hardware test_system test_power
tests/integration cli_fixtures.sh
tests/fixtures/   laptop, desktop, bare              arborescences /proc /sys factices
packaging/arch/   PKGBUILD
```

Choix de conception :

- **Racine système configurable** (`NEXORA_SYSROOT`, `nx_set_root`). Tout accès à `/proc`, `/sys` et `/etc` passe par un préfixe, ce qui permet de tester la détection sans le matériel correspondant. C'est la seule raison d'être de cette indirection.
- **Pas de droits root** : seules des interfaces lisibles par tout utilisateur sont utilisées (pas de numéros de série DMI).
- **Absence de matériel ≠ erreur** : pas de batterie, de PCI, de cpufreq ou de DMI donne des valeurs « inconnues » (`-1`, chaîne vide) et jamais un échec global.
- **Performances** : NEXORA n'écrit pas de fréquences ni de réglages firmware. Le changement de profil passe par `power-profiles-daemon` (`net.hadess.PowerProfiles`), qui gère `platform_profile`, EPP et polkit. Le profil est relu après changement et le résultat est comparé à la demande. Sans daemon, sans sd-bus ou avec un profil non proposé, la commande échoue avec une raison explicite et ne prétend jamais avoir réussi.
- **`nexora-performance` (Bash) n'est pas encore remplacé** : il reste utilisé par l'ISO tant que le paquet `nexora` n'est pas intégré par un dépôt local et testé dans le live.

## Ce qui n'est pas vérifié

- Le code D-Bus n'a pas encore été exécuté contre un vrai `power-profiles-daemon`. Les tests actuels couvrent le parsing, la correspondance des profils et le comportement sans backend.
- Les tests PCI/GPU nécessitent des noms de répertoires contenant `:` ; ils sont préparés au moment du build (`tests/stage-fixtures.sh`) et ne tournent donc que sous Linux.
- Le profil Archiso n'a pas été reconstruit ni démarré sous QEMU après le retrait de Python.

## Applications par défaut

Paquets vérifiés dans les dépôts Arch : `firefox`, `thunar`, `mousepad`, `xfce4-terminal`, `file-roller`, `ristretto`, `xfce4-screenshooter`, `evince`, `galculator`, `parole`, `pavucontrol`, `xfce4-taskmanager`, `xfce4-settings`. Evince est choisi plutôt que MuPDF pour son interface complète. Les associations de fichiers par défaut sont dans `profile/airootfs/etc/xdg/mimeapps.list`.

Python reste une **dépendance interne** : `archinstall`, `firewalld` et `apparmor` en dépendent dans les dépôts Arch. Il n'est pas proposé comme application.

## Reporté volontairement

Sécurité (NEXORA Security Center/Monitor, pare-feu, AppArmor, auditd, USBGuard, ClamAV, intégrité, LUKS2/Secure Boot) et NEXORA VPN (WireGuard, OpenVPN, DNS, Kill Switch) ne sont **pas implémentés**. Constats utiles pour la suite :

- `firewalld`, `apparmor`, `audit`, `usbguard`, `clamav`, `nftables`, `sbctl`, `cryptsetup`, `tpm2-tools`, `wireguard-tools`, `openvpn`, `networkmanager-openvpn` existent dans les dépôts officiels.
- **AIDE n'est pas dans les dépôts officiels** (AUR uniquement) : il faudra soit accepter un paquet tiers clairement identifié, soit choisir une autre approche d'intégrité.
- Un Kill Switch n'est annoncé qu'après des tests de fuite IPv4/IPv6/DNS réels dans un environnement isolé.

Chaque composant sera développé et testé séparément, dans l'ordre indiqué dans la feuille de route, sans fonctionnalité marquée terminée avant ses tests.

## Revue de sécurité (2026-12-21)

Aucun secret dans l'arbre ni dans l'historique git. Aucune faille d'exécution de code ou de corruption mémoire trouvée dans le code natif ; plusieurs défauts de robustesse corrigés, tous couverts par `tests/unit/test_hostile.c` (fixture générée dans `tests/stage-fixtures.sh`, exécutée sous ASan/UBSan et Valgrind en CI).

Corrigé :
- **Dépassements d'entiers signés (comportement indéfini)** dans `battery.c` (produits énergie×tension, `energy*100`, conversions `(int)`) et `system_info.c` (uptime `1e999` → conversion double→entier). Les valeurs hors plage vraisemblable (> 1e12) sont traitées comme inconnues.
- **Injection de séquences d'échappement terminal** : nom de CPU, hostname, DMI, os-release, noms `pci.ids`, pilotes. Les caractères de contrôle sont remplacés par `?` à la lecture (`nx_read_attr`, `nx_clean`) ; un attribut n'est lu que sur sa première ligne, ce qui empêche de forger de fausses lignes dans la sortie.
- **Lignes trop longues découpées en « fausses lignes »** (`/proc/cpuinfo`, `meminfo`, `os-release`) : `nx_fgets_line` jette le reste de la ligne.
- **`NEXORA_SYSROOT`** : ignoré pour les processus set-uid (`secure_getenv`). Un futur service privilégié ne doit jamais l'accepter.
- **`nexora-auto-performance.service`** (root, sans restriction) : durcissement systemd ajouté (`NoNewPrivileges`, `ProtectSystem=strict`, `RestrictAddressFamilies=AF_UNIX`, etc.). `MemoryDenyWriteExecute` volontairement omis car `powerprofilesctl` est un script Python. **Non testé en conditions réelles** (pas de démarrage de l'ISO possible ici).

Constats non corrigés (décisions à prendre) :
- **Live ISO : l'utilisateur `nexora-live` est en autologin avec `sudo` sans mot de passe** (`/etc/sudoers.d/10-nexora-live`). C'est voulu pour un live, mais cela équivaut à root pour quiconque accède à la session. Ces fichiers ne doivent jamais se retrouver sur un système installé ; le profil `archinstall` futur devra le vérifier.
- `nexora-performance` (Bash) dépend de `powerprofilesctl`, qui est un script Python : Python reste donc requis dans le live tant que `nexora performance` ne le remplace pas.
- Les actions GitHub de la CI sont référencées par tag (`@v4`), pas par SHA : un tag déplacé exécuterait du code tiers. À épingler par SHA.
- `scripts/publish-github.*` font `git add -A` : tout fichier non ignoré (clé, `.env`) serait publié. Le `.gitignore` est minimal.
- Les octets 0x80–0xFF (UTF-8 valide ou non) ne sont pas filtrés ; les contrôles C1 8 bits ne concernent que de rares terminaux non UTF-8.
