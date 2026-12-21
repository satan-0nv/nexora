# NEXORA Linux

**NEXORA Linux** est un prototype de distribution GNU/Linux basée sur Arch Linux. Le dépôt contient un profil Archiso personnalisé pour produire une ISO live x86_64 avec XFCE, Firefox, Python et un ensemble de pilotes/firmwares libres courants.

> État : prototype `0.1.0`. L'ISO n'a pas encore été construite ni testée sur du matériel réel. Ne remplace pas ton système principal sans l'avoir testée en machine virtuelle et sauvegardé tes données.

## Objectifs

- Base Arch Linux et installation guidée via `archinstall`.
- Bureau XFCE pour limiter l'empreinte mémoire et rester fluide sur des configurations modestes.
- Firefox, Python, pip, virtualenv, Git et outils de développement inclus dans l'image live.
- Firmwares Linux, microcodes Intel/AMD, Mesa et pilotes Vulkan libres courants.
- Profils d'énergie via `power-profiles-daemon` : équilibré, performance et économie d'énergie lorsque le matériel les expose.
- ISO live démarrant en UEFI et BIOS legacy, via le profil Archiso officiel `releng`.

## Compatibilité

La première cible est **x86_64**. NEXORA inclut les firmwares Linux et plusieurs composants graphiques libres pour couvrir beaucoup de PC Intel et AMD, ainsi que Nouveau pour une partie des GPU NVIDIA. Il n'existe pas de compatibilité universelle : certains Wi-Fi, GPU NVIDIA récents, portables hybrides et matériels propriétaires peuvent nécessiter des paquets ou réglages supplémentaires. Le pilote NVIDIA propriétaire n'est pas forcé dans l'ISO.

## Construire l'ISO

La construction est prévue sur une machine Arch Linux à jour, pas directement depuis Windows.

```bash
sudo pacman -Syu --needed archiso git
git clone https://github.com/satanbruleur2juif/nexora.git
cd nexora
./scripts/build-iso.sh
```

L'ISO sera placée dans `out/`. Lance le script avec ton compte normal, sans `sudo` : `mkarchiso` utilise un espace de noms utilisateur. Le script copie le profil `releng` fourni par `archiso`, applique les ajouts NEXORA, puis lance `mkarchiso`. Il ne modifie pas `/usr/share/archiso` et repart d'un dossier de travail propre à chaque compilation pour éviter les caches obsolètes. Les paquets Firefox/Python sont inclus dans le live ISO ; pour les retrouver aussi sur le système installé, choisir XFCE4 et ajouter `firefox python python-pip python-virtualenv git power-profiles-daemon` dans le champ des paquets supplémentaires d’`archinstall`.

## Tester dans QEMU

```bash
sudo pacman -S --needed qemu-desktop
./scripts/test-qemu.sh
```

Le script utilise KVM lorsqu'il est disponible et repasse en émulation logicielle sinon.

## Publier une copie

Les scripts `scripts/publish-github.sh` et `scripts/publish-github.ps1` publient une copie autonome dans un nouveau dépôt privé à l'aide de GitHub CLI. Ils refusent de pousser si un remote `origin` est déjà configuré.

## Structure

```text
profile/      Profil et fichiers ajoutés à l'image live
scripts/      Build ISO, test QEMU et publication GitHub
docs/         Documentation matérielle, installation et roadmap
```

## Références

- [Archiso — dépôt officiel](https://github.com/archlinux/archiso)
- [Documentation des profils Archiso](https://github.com/archlinux/archiso/blob/master/docs/README.profile.rst)
- [ArchWiki — archiso](https://wiki.archlinux.org/title/Archiso)

NEXORA est un projet indépendant et n'est ni affilié à Arch Linux ni approuvé par ses mainteneurs.