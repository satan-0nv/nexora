<p align="center">
  <img src="profile/airootfs/usr/share/icons/hicolor/scalable/apps/nexora-logo.svg" width="96" alt="Logo de NEXORA Linux">
</p>

<h1 align="center">NEXORA Linux</h1>

<p align="center">
  Une distribution de bureau basée sur Arch Linux : trois éditions, un installateur guidé, des réglages prêts à l'emploi.
</p>

<p align="center">
  <a href="https://github.com/satanbruleur2juif/nexora/actions/workflows/ci.yml"><img src="https://github.com/satanbruleur2juif/nexora/actions/workflows/ci.yml/badge.svg" alt="État des tests"></a>
</p>

> [!WARNING]
> **NEXORA Linux est encore en phase de test.** L'installer sur ta propre machine se fait **à tes risques et périls**.
>
> - L'installation **efface tout le disque choisi**. Sauvegarde tes données avant.
> - Essaie d'abord dans une machine virtuelle, ou sur un PC dont tu n'as pas besoin.
> - Le système n'a pas été validé sur du matériel réel : Wi-Fi, mise en veille, carte graphique ou imprimante peuvent ne pas fonctionner.
> - Le logiciel est fourni sans aucune garantie. Les auteurs ne sont pas responsables d'une perte de données ou d'une panne.

![Bureau de l'édition standard](docs/images/bureau-standard.png)

## Sommaire

- [Éditions](#éditions)
- [Fonctionnalités](#fonctionnalités)
- [Configuration requise](#configuration-requise)
- [Images ISO et sommes SHA-256](#images-iso-et-sommes-sha-256)
- [Installation](#installation)
- [Mises à jour](#mises-à-jour)
- [État des tests](#état-des-tests)
- [Construire depuis les sources](#construire-depuis-les-sources)
- [Structure du dépôt](#structure-du-dépôt)
- [Contribuer et signaler un problème](#contribuer-et-signaler-un-problème)
- [Licences](#licences)

## Éditions

| Édition | Bureau | Pour qui | Mémoire conseillée |
|---|---|---|---|
| **Lite** | XFCE, barre simple, sans effets | Petits PC et anciens portables (ex. i7-5500U) | 2 à 4 Go |
| **Standard** | XFCE, barre avec moniteurs système et contrôle du son | La plupart des PC | 4 Go et plus |
| **Full** | KDE Plasma, suite bureautique, graphisme et vidéo | PC récents (ex. i5-11400) | 8 Go et plus |

La mémoire conseillée est une estimation. Au repos, le bureau occupe environ 300 Mo dans l'édition Lite et 380 Mo dans l'édition Standard, mesurés dans un conteneur de test.

## Fonctionnalités

- **Installateur guidé**, une question par écran : langue, clavier, compte, disque, résumé. Chiffrement complet du disque (LUKS 2) au choix.
- **Bureau classique** : barre en bas, menu à gauche, thèmes clair et sombre, entièrement personnalisable.
- **Mises à jour réversibles** : une sauvegarde Timeshift est faite avant chaque mise à jour.
- **Paramètres** : une seule fenêtre pour tout régler, avec une recherche : styles complets, écran de connexion, couleurs, barre, fenêtres, effets, polices, programmes au démarrage… Tu peux annuler, enregistrer tes réglages et les reprendre sur un autre PC : voir [docs/SETTINGS.md](docs/SETTINGS.md).
- **Python 3.14** et `pip`, déjà installés.
- **NEXORA Security** : vérifie le pare-feu, les mises à jour, les comptes, le chiffrement et les services, explique les problèmes et propose une correction. Alertes en direct sur le bureau, blocage des clés USB inconnues et AppArmor en option : voir [docs/SECURITY.md](docs/SECURITY.md).
- **NEXORA Antivirus** : cherche les virus connus avec ClamAV, et surveille depuis le noyau (eBPF) ce que font les programmes. Un programme qui rend tes fichiers illisibles ou vole tes mots de passe est mis en pause, et tu décides. Rien n'est supprimé tout seul ; le bouclier et ClamAV s'allument à la demande : voir [docs/ANTIVIRUS.md](docs/ANTIVIRUS.md).
- **NEXORA VPN** : importe un profil WireGuard ou OpenVPN, montre l'état réel, choisit le serveur le plus proche, cherche les fuites, et peut bloquer Internet hors du VPN. Il se connecte seul, sauf sur tes réseaux de confiance. Aucun serveur n'est fourni : voir [docs/VPN.md](docs/VPN.md).
- **NEXORA Terminal** : onglets, écran partagé, recherche, cinq thèmes, avertissement avant de coller plusieurs lignes. Terminal par défaut des éditions Lite et Standard ; Konsole reste celui de Full.
- **Dix fonds d'écran** inclus.
- **Écran de démarrage** avec saisie du mot de passe du disque.
- **Portables** : pourcentage de batterie, profils d'énergie, pavé tactile, mises à jour du firmware sur demande.
- **Mémoire** : swap compressé, et protection contre les blocages quand la mémoire est pleine (éditions XFCE).
- **Impression et numérisation** démarrées seulement à la demande.
- **Pare-feu** activé par défaut, administrateur par `sudo`, compte `root` verrouillé.
- **Aucune télémétrie** ajoutée par NEXORA, et celle de Firefox est désactivée.
- **Outils natifs en C** (`nexora`) pour la détection du matériel et les performances : voir [docs/NATIVE.md](docs/NATIVE.md).

![Huit des fonds d'écran de NEXORA](docs/images/fonds.jpg)

## Configuration requise

| | |
|---|---|
| Processeur | x86_64 (64 bits) |
| Disque | 20 Gio au minimum, effacé en entier par l'installateur guidé |
| Démarrage | UEFI ou BIOS ; **Secure Boot doit être désactivé** |
| Réseau | Connexion internet pendant l'installation |

NEXORA vise les PC vendus depuis 2018. Sur 706 puces de cette période comparées automatiquement (graphismes, Wi-Fi, réseau, son, stockage), 686 ont un pilote, soit 97 %. Cela ne garantit pas que tout fonctionne sur un modèle donné : voir [docs/COMPATIBILITY.md](docs/COMPATIBILITY.md).

Écran noir ? Choisis l'entrée **affichage de secours** au démarrage de l'ISO.

## Images ISO et sommes SHA-256

<!-- iso:start -->
Version 2.0.0, images construites le 24 décembre 2026.

| Édition | Fichier | Taille | SHA-256 |
|---|---|---|---|
| **Lite** | `nexora-lite-2.0.0-x86_64.iso` | 2.02 Go | `f1930bfeebe9d98d2987feb52777428c1d0ed64db8bcaf378084726a0944221e` |
| **Standard** | `nexora-2.0.0-x86_64.iso` | 2.29 Go | `cfa27b8981dcd49ac32aa2abcbdf992d28d8dc29e75b66317e42ce4c6b03f962` |
| **Full** | `nexora-full-2.0.0-x86_64.iso` | 3.72 Go | `a9398016fb46f0417fcd2bf6a4ca2ede25a5eab4e705e102cb0d2fccd1aaccd1` |
<!-- iso:end -->

Les ISO ne sont pas encore proposées en téléchargement public. Avant d'utiliser une image, compare sa somme avec le tableau. Si elle est différente, **n'utilise pas le fichier** : il est incomplet ou modifié.

Sous Windows (PowerShell) :

```powershell
Get-FileHash .\nexora-2.0.0-x86_64.iso -Algorithm SHA256
```

Sous Linux :

```bash
sha256sum nexora-2.0.0-x86_64.iso
```

Les ISO ne sont pas signées : la somme détecte un fichier abîmé, mais ne prouve pas à elle seule qui l'a créé.

## Installation

1. Copie l'ISO sur une clé USB, par exemple avec [Rufus](https://rufus.ie) ou [Ventoy](https://www.ventoy.net).
2. Désactive Secure Boot, puis démarre sur la clé.
3. Essaie le système, puis ouvre **Installer NEXORA Linux**.
4. Réponds aux écrans. Rien n'est effacé avant la case de confirmation du résumé.
5. Redémarre sans la clé.

Le guide complet, avec l'installation à côté d'un autre système, est dans [docs/INSTALLATION.md](docs/INSTALLATION.md).

## Mises à jour

```bash
nexora-update              # sauvegarde, puis mise à jour
nexora-update --check      # liste les mises à jour, sans rien changer
nexora-update --rollback   # restaure une sauvegarde
```

Une notification prévient à l'ouverture de session quand des mises à jour attendent. Rien ne s'installe sans ton accord. Les paquets viennent des dépôts signés d'Arch Linux et du dépôt signé de NEXORA ; un paquet modifié est refusé.

## État des tests

Chaque modification passe des tests automatiques :

| Vérifié automatiquement | Pas encore vérifié |
|---|---|
| Outils natifs : GCC, Clang, analyse mémoire, plusieurs architectures | Matériel réel, tous modèles confondus |
| Installation des trois éditions et de tous leurs paquets | Pilote NVIDIA propriétaire |
| Partitions, chiffrement et chargeur de démarrage | Wi-Fi, Bluetooth, pavé tactile, mise en veille |
| Démarrage du système installé et de l'ISO en machine virtuelle | Imprimantes et scanners réels |
| Écrans de l'installateur, clavier AZERTY, impression simulée | Restauration d'une sauvegarde sur Btrfs |

La suite prévue est dans [docs/ROADMAP.md](docs/ROADMAP.md).

## Construire depuis les sources

La construction demande un système Arch Linux à jour.

```bash
sudo pacman -Syu --needed archiso git base-devel meson hwdata power-profiles-daemon systemd-libs
git clone https://github.com/satanbruleur2juif/nexora.git
cd nexora
bash scripts/build-iso.sh --edition standard   # ou lite, full
```

L'ISO est créée dans `out/`. Lance le script avec ton compte normal, sans `sudo`. Pour l'essayer dans QEMU :

```bash
sudo pacman -S --needed qemu-desktop
bash scripts/test-qemu.sh
```

Pour compiler et tester seulement les outils natifs :

```bash
meson setup build
meson compile -C build
meson test -C build --print-errorlogs
```

## Structure du dépôt

| Dossier | Contenu |
|---|---|
| `profile/` | Fichiers et listes de paquets du système, par édition |
| `src/`, `include/` | Outils natifs en C |
| `apps/` | Paramètres, NEXORA Security, NEXORA Antivirus, NEXORA VPN et NEXORA Terminal, en C++ ; bouclier du noyau en C (eBPF) ; fenêtre de l'antivirus en Rust (Tauri) |
| `packaging/` | Recettes des paquets Arch |
| `scripts/` | Construction des ISO, des paquets et du dépôt signé |
| `tests/` | Tests unitaires, d'intégration et de démarrage |
| `docs/` | Installation, compatibilité, outils natifs, feuille de route |

## Contribuer et signaler un problème

Ouvre un [ticket](https://github.com/satanbruleur2juif/nexora/issues) en indiquant l'édition, le modèle du PC, ce que tu as fait et ce qui s'est passé. Retire les informations personnelles des journaux avant de les joindre.

## Licences

Le dépôt est distribué sous la licence du fichier [LICENSE](LICENSE). L'outil natif `nexora` est sous GPL-3.0-or-later. Les logiciels inclus dans les ISO gardent leur propre licence.

NEXORA est un projet indépendant, ni affilié à Arch Linux ni approuvé par ses mainteneurs. Le projet est développé avec l'aide de Claude.
