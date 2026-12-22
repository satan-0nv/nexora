# made with claude btw
# NEXORA Linux

**NEXORA Linux** est un prototype de distribution GNU/Linux basée sur Arch Linux. Le dépôt contient un profil Archiso personnalisé pour produire une ISO live x86_64 avec XFCE, un bureau complet prêt à l'emploi et un ensemble de pilotes/firmwares libres courants.

> État : prototype `2.0.0`. L'ISO n'a pas encore été construite ni testée sur du matériel réel. Ne remplace pas ton système principal sans l'avoir testée en machine virtuelle et sauvegardé tes données.

## Objectifs

- Base Arch Linux et installateur graphique étape par étape (`archinstall` reste disponible en mode texte).
- Bureau XFCE pour limiter l'empreinte mémoire et rester fluide sur des configurations modestes.
- Bureau complet dès la première connexion : Firefox, Thunar, Mousepad, XFCE Terminal, File Roller, Ristretto, Evince, Galculator, Parole, Pavucontrol, capture d'écran, gestionnaire de tâches et paramètres XFCE, avec associations de fichiers par défaut.
- Outils natifs en C (`nexora`) : détection matérielle et gestionnaire de performances au-dessus de `power-profiles-daemon`. Voir [docs/NATIVE.md](docs/NATIVE.md).
- Python n'est plus une application proposée à l'utilisateur ; il reste seulement une dépendance interne d'`archinstall`.
- Firmwares Linux, microcodes Intel/AMD, Mesa et pilotes Vulkan libres courants.
- Profils d'énergie via `power-profiles-daemon` : équilibré, performance et économie d'énergie lorsque le matériel les expose.
- ISO live démarrant en UEFI et BIOS legacy, via le profil Archiso officiel `releng`.

## Compatibilité

Voir [docs/COMPATIBILITY.md](docs/COMPATIBILITY.md) pour ce qui est testé, non testé et non pris en charge.

La première cible est **x86_64**. NEXORA inclut les firmwares Linux et plusieurs composants graphiques libres pour couvrir beaucoup de PC Intel et AMD, ainsi que Nouveau pour une partie des GPU NVIDIA. Il n'existe pas de compatibilité universelle : certains Wi-Fi, GPU NVIDIA récents, portables hybrides et matériels propriétaires peuvent nécessiter des paquets ou réglages supplémentaires. Le pilote NVIDIA propriétaire n'est pas forcé dans l'ISO.

## Trois ISO, trois éditions

| Édition | Bureau | Pour qui | RAM conseillée |
|---|---|---|---|
| `lite` | XFCE, une barre des tâches simple, sans effets | petits PC et anciens portables (ex. i7-5500U) | 2 à 4 Go |
| `standard` | XFCE, barre en bas façon Linux Mint, moniteurs système et volume/média | la plupart des PC | 4 Go et plus |
| `full` | KDE Plasma (Wayland), barre en bas façon Linux Mint (disposition avec dock au choix), suite bureautique, graphisme et vidéo | PC récents (ex. i5-11400) | 8 Go et plus |

Les quantités de RAM sont des estimations, pas des mesures. Chaque édition se construit avec `./scripts/build-iso.sh --edition lite|standard|full` ; l'ISO `standard` s'appelle `nexora-…iso`, les autres `nexora-lite-…iso` et `nexora-full-…iso`. Le workflow GitHub « Build ISO » construit les trois.

Si une machine virtuelle affiche un écran noir avec `full`, active l'accélération 3D de la VM (Plasma utilise Wayland) ou utilise `standard`.

## Construire l'ISO

La construction est prévue sur une machine Arch Linux à jour, pas directement depuis Windows.

```bash
sudo pacman -Syu --needed archiso git
git clone https://github.com/satanbruleur2juif/nexora.git
cd nexora
./scripts/build-iso.sh
```

L'ISO sera placée dans `out/`. Lance le script avec ton compte normal, sans `sudo` : `mkarchiso` utilise un espace de noms utilisateur. Le script copie le profil `releng` fourni par `archiso`, applique les ajouts NEXORA, puis lance `mkarchiso`. Il ne modifie pas `/usr/share/archiso` et repart d'un dossier de travail propre à chaque compilation pour éviter les caches obsolètes. Les applications de bureau sont incluses dans le live ISO ; pour les retrouver aussi sur le système installé, voir [docs/INSTALLATION.md](docs/INSTALLATION.md).

## Tester dans QEMU

```bash
sudo pacman -S --needed qemu-desktop
./scripts/test-qemu.sh
```

Le script utilise KVM lorsqu'il est disponible et repasse en émulation logicielle sinon.

## Compiler les outils natifs

```bash
sudo pacman -S --needed meson gcc pkgconf systemd-libs
meson setup build
meson compile -C build
meson test -C build --print-errorlogs
./build/nexora hardware
```

Le paquet Arch se construit avec `cd packaging/arch && makepkg -f`.

## Publier une copie

Les scripts `scripts/publish-github.sh` et `scripts/publish-github.ps1` publient une copie autonome dans un nouveau dépôt privé à l'aide de GitHub CLI. Ils refusent de pousser si un remote `origin` est déjà configuré.

## Structure

```text
profile/      Profil et fichiers ajoutés à l'image live
src/ include/ Outils natifs en C (bibliothèque `core`, CLI `nexora`)
tests/        Tests unitaires et d'intégration, fixtures matérielles
packaging/    PKGBUILD Arch
scripts/      Build ISO, test QEMU et publication GitHub
docs/         Documentation matérielle, installation et roadmap
```

## Références

- [Archiso — dépôt officiel](https://github.com/archlinux/archiso)
- [Documentation des profils Archiso](https://github.com/archlinux/archiso/blob/master/docs/README.profile.rst)
- [ArchWiki — archiso](https://wiki.archlinux.org/title/Archiso)

NEXORA est un projet indépendant et n'est ni affilié à Arch Linux ni approuvé par ses mainteneurs.
