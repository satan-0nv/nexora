# Compatibilité

« Compatible avec tout » n'est pas une promesse tenable. Ce document dit ce qui est **testé automatiquement**, ce qui est **prévu mais non testé**, et ce qui **n'est pas pris en charge**.

## Outils natifs (`nexora`)

Testés en CI à chaque push (GitHub Actions) :

| Cible | Ce qui est vérifié |
|---|---|
| x86_64, GCC et Clang, debug et release | compilation avec `-Werror`, tests unitaires et d'intégration |
| x86_64, ASan + UBSan, Valgrind | mémoire et comportements indéfinis |
| Ubuntu 22.04 (Meson 0.61, GCC 11) | chaînes d'outils anciennes |
| 32 bits x86 (`-m32`) | hypothèses sur la taille des types |
| aarch64, riscv64, s390x (big-endian) | cross-compilation, tests unitaires exécutés sous qemu-user |
| Alpine Linux (musl, BusyBox, sans systemd) | autre libc, outils minimaux, `power_backend=disabled` |
| Vrai système du runner (VM Azure) | `nexora hardware` / `system` s'exécutent et produisent du JSON valide |

Matériel et environnements gérés (fixtures de test) : portable et fixe, machine sans batterie, sans PCI (cartes ARM), sans DMI, sans cpufreq, sans `platform_profile`, VM/conteneur (`/sys` pauvre), GPU hybrides, GPU de SoC non PCI (DRM), alimentation par USB-C seul, `/proc/cpuinfo` x86, ARM, RISC-V, s390x et PowerPC, topologie CPU inconnue, entrées hostiles ou corrompues.

Principe : l'absence d'un composant donne « inconnu », jamais une erreur globale. Le support D-Bus est optionnel (`-Dpower_backend=disabled` pour les systèmes sans systemd) ; sans lui, `nexora performance` dit clairement qu'il n'est pas disponible.

Non testé sur du matériel réel : le gestionnaire de performances sur un vrai PC, les portables physiques (batteries, GPU hybrides), les cartes ARM réelles (seulement des fixtures et l'émulation), les noyaux très anciens. Les fixtures reproduisent des formats connus ; elles ne remplacent pas un essai sur la machine.

## Autres distributions

Le code se compile avec Meson sur toute distribution Linux (GCC ou Clang, glibc ou musl). Seul un paquet Arch (`packaging/arch/PKGBUILD`) est fourni. Pas de paquets DEB/RPM/APK : à écrire si besoin.

## PC vendus depuis 2018

La CI compare la liste publique des puces PCI avec les pilotes du noyau livré. Mesure du 23 décembre 2026 : **686 puces sur 706 (97,2 %) ont un pilote**.

| Famille | Puces reconnues |
|---|---|
| Graphismes AMD | 118 / 118 |
| Graphismes NVIDIA (pilote libre) | 264 / 264 |
| Graphismes Intel | 157 / 171 |
| Wi-Fi Intel | 14 / 17 |
| Wi-Fi Realtek, MediaTek, Qualcomm | 28 / 29 |
| Ethernet Intel, Realtek, Aquantia | 66 / 68 |
| Son Intel et AMD | 17 / 17 |
| SSD Samsung et contrôleurs Intel VMD | 22 / 22 |

Ce chiffre compte des puces, pas des PC vendus, et seulement ces familles. Il dit qu'un pilote reconnaît la puce, pas que tout fonctionne : veille, micro, webcam ou lecteur d'empreintes dépendent de chaque modèle. Il ne permet donc pas d'annoncer « 99 % des PC ».

À savoir avant d'installer :

- **Secure Boot** est activé d'usine sur la plupart de ces PC : il faut le désactiver dans le BIOS.
- **SSD invisible** : passer le contrôleur du mode RAID / Intel RST au mode AHCI. Un Windows déjà installé peut alors ne plus démarrer.
- **Écran noir** : choisir l'entrée *affichage de secours* du menu de l'ISO (UEFI), ou *recovery mode* sur le système installé.
- **Non pris en charge ou non vérifié** : Mac avec puce T2 ou Apple Silicon, PC ARM, Wi-Fi Broadcom, webcams MIPI (certains portables Intel récents), modems 4G/5G, lecteurs d'empreintes.

## Image ISO

- **x86_64 uniquement** (Archiso). Pas d'image ARM.
- Démarrage **BIOS et UEFI** (profil `releng` d'Arch). **Secure Boot non pris en charge.**
- Pilotes graphiques libres (Intel, AMD, Nouveau). **Le pilote NVIDIA propriétaire n'est pas inclus** ; certains Wi-Fi ou GPU récents peuvent exiger des paquets supplémentaires.
- Démarrage de l'ISO et des systèmes installés testé en machine virtuelle (BIOS et UEFI). Aucun essai sur du matériel réel.
