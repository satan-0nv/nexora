# Roadmap

## 0.1.0 — socle de la distribution

- [x] Profil Archiso releng comme base.
- [x] Environnement live XFCE.
- [x] Firefox, applications XFCE par défaut et Git dans l'image live (Python retiré des applications utilisateur).
- [x] Microcodes et firmware du profil officiel.
- [x] Pilotes graphiques libres courants et profils d'énergie.
- [x] Lanceur `archinstall`.
- [ ] Construire l'ISO sur un hôte Arch Linux.
- [ ] Tester le démarrage BIOS/UEFI sous QEMU.
- [ ] Tester sur plusieurs PC Intel/AMD et documenter les résultats.

## 0.2.0 — expérience d'installation

- [ ] Profil `archinstall` NEXORA dédié pour installer les paquets de base sur le système cible.
- [ ] Vérifications post-installation et assistant de première configuration.
- [ ] Politique de pilotes NVIDIA clairement documentée selon les familles de GPU.
- [ ] Tests de mise à jour et de récupération.

## 0.3.0 — intégration matérielle

- [ ] Détection AC/batterie plus réactive et basculement automatique contrôlé.
- [ ] Tests GPU hybrides et portables.
- [ ] Tests de veille, reprise, audio et Wi-Fi.
- [ ] Décider si plusieurs éditions (minimal / desktop) sont utiles.

## Outils natifs (en cours)

- [x] Bibliothèque `core` : accès sysfs/procfs avec racine configurable, journaux, erreurs.
- [x] Détection CPU, mémoire, PCI/GPU, batterie et secteur, informations système.
- [x] `nexora performance` : profils via `power-profiles-daemon` (D-Bus), lecture de `platform_profile`.
- [x] Tests unitaires sur fixtures (laptop, desktop, machine sans matériel) et test d'intégration du CLI.
- [ ] Première exécution de la CI Linux (compilation GCC/Clang, ASan/UBSan, Valgrind, paquet Arch).
- [ ] Test d'intégration D-Bus du gestionnaire de performances contre un vrai `power-profiles-daemon`.
- [ ] Remplacement de `nexora-performance` (Bash) par `nexora performance` dans l'ISO et le service automatique.
- [ ] Dépôt local de paquets pour intégrer le paquet `nexora` à l'ISO.
- [ ] Vérification du système installé (pas seulement le live).

## Sécurité et VPN (conception, rien d'implémenté)

Ordre prévu : durcissement de l'installation, pare-feu (firewalld/nftables), vérification AppArmor, mises à jour et signatures, services systemd minimaux, journalisation, puis Security Center, ClamAV à la demande, intégrité, USBGuard, Secure Boot/LUKS2 et Security Monitor. NEXORA VPN : NetworkManager d'abord, WireGuard, OpenVPN, puis interface, DNS et Kill Switch, avec tests de fuite réels avant toute annonce de fonctionnalité. Voir [docs/NATIVE.md](NATIVE.md).
