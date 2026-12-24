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
tests/integration cli_fixtures.sh live_user.sh
tests/fixtures/   laptop, desktop, bare              arborescences /proc /sys factices
packaging/arch/   PKGBUILD
```

Choix de conception :

- **Racine système configurable** (`NEXORA_SYSROOT`, `nx_set_root`). Tout accès à `/proc`, `/sys` et `/etc` passe par un préfixe, ce qui permet de tester la détection sans le matériel correspondant. C'est la seule raison d'être de cette indirection.
- **Pas de droits root** : seules des interfaces lisibles par tout utilisateur sont utilisées (pas de numéros de série DMI).
- **Absence de matériel ≠ erreur** : pas de batterie, de PCI, de cpufreq ou de DMI donne des valeurs « inconnues » (`-1`, chaîne vide) et jamais un échec global.
- **Performances** : NEXORA n'écrit pas de fréquences ni de réglages firmware. Le changement de profil passe par `power-profiles-daemon` (`net.hadess.PowerProfiles`), qui gère `platform_profile`, EPP et polkit. Le profil est relu après changement et le résultat est comparé à la demande. Sans daemon, sans sd-bus ou avec un profil non proposé, la commande échoue avec une raison explicite et ne prétend jamais avoir réussi.
- **`nexora-performance` (Bash)** utilise `nexora performance` s'il est installé et retombe sur `powerprofilesctl` (script Python) sinon. Le paquet `nexora` est dans l'ISO et sur le système installé : c'est donc l'outil natif qui sert, le repli ne concerne qu'un système où il a été retiré.

## Ce qui n'est pas vérifié

- Le code D-Bus change réellement le profil d'un vrai `power-profiles-daemon` dans une machine virtuelle (test de démarrage de la CI). L'effet sur la fréquence et la consommation d'un vrai PC n'est pas mesuré.
- Les tests PCI/GPU nécessitent des noms de répertoires contenant `:` ; ils sont préparés au moment du build (`tests/stage-fixtures.sh`) et ne tournent donc que sous Linux.
- L'ISO et les trois éditions installées démarrent en machine virtuelle dans la CI ; aucun essai sur du matériel réel.

## Applications par défaut

Paquets vérifiés dans les dépôts Arch : `firefox`, `thunar`, `mousepad`, `xfce4-terminal`, `file-roller`, `ristretto`, `xfce4-screenshooter`, `evince`, `galculator`, `parole`, `pavucontrol`, `xfce4-taskmanager`, `xfce4-settings`. Evince est choisi plutôt que MuPDF pour son interface complète. Les associations de fichiers par défaut sont dans `profile/airootfs/etc/xdg/mimeapps.list`.

Python 3.14 et `pip` sont préinstallés dans les 3 éditions. `archinstall`, `firewalld` et `apparmor` utilisent ce même Python : sa version suit donc celle d'Arch et n'est pas figée.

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

Relectures indépendantes (trois sous-agents en lecture seule : live ISO, code C, cohérence) — corrigé suite à leurs constats :
- identifiants de topologie CPU `-1` (inconnus) : 8 threads étaient comptés comme 1 cœur ;
- sortie `--json` pouvant contenir de l'UTF-8 invalide, et contrôles C1 laissés passer : `nx_clean` valide maintenant l'UTF-8 (formes trop longues, surrogates, > U+10FFFF, séquences tronquées) ;
- échec d'écriture sur la sortie standard ignoré (code retour 0) ;
- tampon non terminé après une erreur de lecture ; ligne contenant un NUL qui avalait la suivante ;
- `create-live-user` : fichier temporaire laissé après une erreur, règle sudo installée sans `visudo`, variables de test honorées par un script root, groupe `autologin` manquant pour LightDM.
Limite connue, non corrigée : seuls les adaptateurs de type `Mains` comptent comme secteur ; une machine n'exposant que des alimentations `USB`/USB-C ne verra pas son état secteur (je n'ai pas pu vérifier la sémantique de ces types sur du matériel réel).

Constats non corrigés (décisions à prendre) :
- **Live ISO : `nexora-live` reste équivalent root par conception** (autologin, `sudo` sans mot de passe). Corrigé : ces droits ne sont plus des fichiers de l'image. `create-live-user` les génère au démarrage, seulement si `/run/archiso` existe (`ConditionPathExists` sur le service), après validation par `visudo`. Un système installé ne les a donc pas. Vérifié par `scripts/check-build-profile.sh` (aucun sudoers/autologin statique dans l'image) et `tests/integration/live_user.sh`. Non vérifié : démarrage réel de l'ISO.
- `nexora-performance` utilise désormais `nexora` en priorité ; `powerprofilesctl` (Python) n'est qu'un repli. Python reste de toute façon présent dans le live à cause d'`archinstall`.
- Actions GitHub de la CI : **épinglées par SHA** (corrigé).
- `scripts/publish-github.*` : refusent maintenant de publier des fichiers ressemblant à des secrets et le `.gitignore` en exclut plusieurs types. `git add -A` reste utilisé : un secret au nom inhabituel passerait.
- Les octets 0x80–0xFF (UTF-8 valide ou non) ne sont pas filtrés ; les contrôles C1 8 bits ne concernent que de rares terminaux non UTF-8.

## Noyau

NEXORA garde le noyau d'Arch, sans version modifiée : elle reçoit ainsi les correctifs de sécurité le jour même. Sa configuration a été relue (7.3.9) : préemption, 1000 Hz, `sched_ext`, NTSYNC et MGLRU y sont déjà.

Un seul frein a été trouvé : `zswap`, actif par défaut, compresse la mémoire avant un swap qui l'est déjà (zram). NEXORA le coupe (`/usr/lib/tmpfiles.d/nexora-memory.conf`). Mesure en machine virtuelle, un programme de 1200 Mo limité à 500 Mo de mémoire : il termine en 6 à 7 s sans `zswap` (2 essais), et il est arrêté avant la fin avec `zswap` (2 essais). La limite par programme rend ce cas plus sévère qu'un usage normal.

Zen, la variante réputée « plus rapide », a été comparée au noyau d'Arch (7.3.9, même version) sur GitHub : 4 machines, 24 séries, 72 démarrages (`tests/bench/kernel_vm.sh`, `.github/workflows/kernel-compare.yml`). Arch est mesuré deux fois par série pour connaître le bruit.

| Mesure | Arch | Zen |
| --- | --- | --- |
| Délai de réveil (p99), processeur surchargé par un autre programme | 1,42 ms | 0,82 ms |
| Délai de réveil (p99), pendant une compilation | 1,55 ms | 0,85 ms |
| Images en retard à 60 images/s, au pire | 0,02 % | 0 % |
| Compilation | 2,98 s | 2,97 s |
| Mémoire pleine | 15,17 s | 14,51 s |
| Démarrage du noyau | 0,36 s | 0,36 s |

Zen réagit plus vite quand le processeur est surchargé, mais aucune différence visible à 60 images/s n'est apparue. NEXORA garde donc le noyau d'Arch : correctifs plus rapides et modules NVIDIA déjà compilés, alors que Zen demande `dkms`. Zen reste un choix possible pour le jeu. Les vrais jeux et l'autonomie n'ont pas été mesurés.

Un noyau allégé pour Lite a aussi été construit et mesuré (`packaging/kernel`, 3 machines, 15 séries, 45 démarrages) : 28 Mo de mémoire et 53 Mo de disque en moins, démarrage du noyau de 0,37 à 0,29 s, mais aucune différence à 60 images/s. Il n'est pas livré : il faudrait le reconstruire à chaque correctif de sécurité, et les modules NVIDIA d'Arch ne vont qu'avec le noyau d'Arch.

## Démarrage de Lite

Les modules de la barre des tâches (menu, programmes, son, énergie, notifications) tournaient chacun dans leur programme. Dans Lite, ils sont chargés par la barre elle-même : `/usr/local/share/xfce4/panel/plugins` passe avant les fiches d'Arch, sans les modifier. Mémoire utilisée après l'ouverture du bureau, en machine virtuelle, un démarrage avant et un après : **592 Mo, puis 523 Mo**. La zone de notification reste à part, comme le prévoit XFCE. En contrepartie, un module qui plante emporte la barre.

Les grandes pages (`always` ou `madvise`) ne changent pas la mémoire utilisée par le bureau Lite : 591 et 595 Mo. Le réglage d'Arch est conservé.
