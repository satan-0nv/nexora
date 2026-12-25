# Roadmap

## 2.0.0 — socle de la distribution

- [x] Profil Archiso releng comme base.
- [x] Environnement live XFCE.
- [x] Firefox, applications XFCE par défaut et Git dans l'image live (Python retiré des applications utilisateur).
- [x] Microcodes et firmware du profil officiel.
- [x] Pilotes graphiques libres courants et profils d'énergie.
- [x] Lanceur `archinstall`.
- [x] Construire l'ISO sur un hôte Arch Linux (conteneur, en CI).
- [x] Tester le démarrage BIOS/UEFI sous QEMU (en CI).
- [ ] Tester sur plusieurs PC Intel/AMD et documenter les résultats.

## 2.1.0 — expérience d'installation

- [x] Installateur NEXORA étape par étape : clavier en premier, disque entier, chiffrement, BIOS et UEFI (testé sur disque virtuel).
- [x] Installation complète et premier démarrage en VM (en CI) ; [ ] sur un vrai PC.
- [x] Écran de démarrage, avec le mot de passe du disque.
- [ ] Secure Boot, activé d'usine sur la plupart des PC récents.
- [x] Écran de bienvenue, langue et clavier (testés avec des programmes simulés).
- [x] Pilotes NVIDIA selon la famille de GPU ; [ ] essai sur une vraie carte.
- [x] Mise à jour avec un point de retour ; retour réel après un système cassé (en VM, avec Btrfs) ; [ ] restauration Timeshift (ext4).
- [x] Installation à côté de Windows (faux Windows, en VM) ; [ ] avec un vrai Windows.
- [x] Choix des logiciels à l'installation.
- [x] Copie des documents sur un disque externe, chiffrée si on le veut : voir [docs/BACKUP.md](BACKUP.md).
- [x] Fenêtre Bluetooth et mode nuit pour Lite et Standard.
- [x] Pare-feu nftables (règles chargées par un vrai noyau en CI).
- [x] Mode jeu facultatif ; [ ] essai d'un jeu.
- [x] Outils du dépôt signé ; [ ] clé de signature et hébergement public.

## 2.2.0 — intégration matérielle

- [ ] Détection AC/batterie plus réactive et basculement automatique contrôlé.
- [ ] Tests GPU hybrides et portables.
- [ ] Tests de veille, reprise, audio et Wi-Fi.
- [ ] Décider si plusieurs éditions (minimal / desktop) sont utiles.

## Outils natifs (en cours)

- [x] Bibliothèque `core` : accès sysfs/procfs avec racine configurable, journaux, erreurs.
- [x] Détection CPU, mémoire, PCI/GPU, batterie et secteur, informations système.
- [x] `nexora performance` : profils via `power-profiles-daemon` (D-Bus), lecture de `platform_profile`.
- [x] Tests unitaires sur fixtures (laptop, desktop, machine sans matériel) et test d'intégration du CLI.
- [x] Première exécution de la CI Linux (compilation GCC/Clang, ASan/UBSan, Valgrind, paquet Arch).
- [x] Test d'intégration D-Bus du gestionnaire de performances contre un vrai `power-profiles-daemon` (en VM).
- [x] Paquet `nexora` livré dans l'ISO et sur le système installé.
- [ ] Vérification du système installé (pas seulement le live).

## NEXORA VPN et NEXORA Terminal

- [x] VPN WireGuard et OpenVPN, fenêtre, recherche de fuites, blocage hors VPN : voir [docs/VPN.md](VPN.md).
- [x] Terminal en C++ : onglets, écran partagé, recherche, thèmes.
- [ ] Essai du VPN sur un vrai portable : veille, changement de Wi-Fi, fournisseurs du commerce.
- [ ] IKEv2.

## Sécurité

- [x] Centre de sécurité : vérifications réelles, fenêtre, rapport : voir [docs/SECURITY.md](SECURITY.md).
- [x] NEXORA Antivirus : analyses, quarantaine, téléchargements : voir [docs/ANTIVIRUS.md](ANTIVIRUS.md).
- [x] Bouclier dans le noyau (eBPF) : rançongiciels, vol de mots de passe, accès à distance, et fenêtre Tauri sur Standard et Full.
- [ ] Essai du bouclier pendant plusieurs semaines sur de vrais PC, pour connaître ses fausses alertes.
- [x] Intégrité des fichiers du système, failles connues.
- [x] AppArmor en option, avec retour en arrière.
- [x] Alertes en direct et historique.
- [x] Paramètres : une fenêtre pour tous les réglages, voir [docs/SETTINGS.md](SETTINGS.md).
- [x] Blocage des clés USB inconnues, sans toucher au clavier.
- [ ] Secure Boot.
