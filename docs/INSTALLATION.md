# Installation et premier démarrage

> L'installation est testée dans un conteneur Arch en CI (paquets, services, réglages, pare-feu). Le partitionnement, le chargeur de démarrage et le premier démarrage ne le sont pas : essaie d'abord dans une machine virtuelle et sauvegarde tes données.

1. Démarrer l'ISO de l'édition voulue. L'écran **Bienvenue dans NEXORA** permet de choisir la langue et le clavier.
2. Se connecter à internet : les paquets sont téléchargés pendant l'installation.
3. Ouvrir **Installer NEXORA Linux**. L'assistant `archinstall` prépare le disque et le système de base :
   - vérifier deux fois le disque cible, son contenu peut être effacé ;
   - choisir le chargeur de démarrage et créer un utilisateur administrateur (sudo) ;
   - laisser **Profile** vide, NEXORA installe son propre bureau ensuite.
4. Juste après, NEXORA demande la langue, le clavier, le fuseau horaire et le nom de l'ordinateur. Si le clavier choisi n'est pas celui utilisé pour taper les mots de passe, il prévient ; sur un disque chiffré, le mot de passe du disque garde l'ancien clavier.
5. L'installateur ajoute ensuite automatiquement l'édition NEXORA : bureau, applications, thème, outils et services. Une carte NVIDIA récente est détectée et son pilote proposé.
6. Redémarrer sans l'ISO.

Si la connexion coupe pendant l'étape 5, relancer depuis le live : `nexora-install --resume`.

## Outils du système installé

| Commande | Rôle |
|---|---|
| `nexora-welcome` | Écran de bienvenue, accès à tous les outils |
| `nexora-customize` | Barres, couleurs, effets (éditions XFCE) |
| `nexora-language fr` | Langue et clavier (`--list` pour les choix) |
| `nexora-update` | Sauvegarde Timeshift, puis mise à jour |
| `nexora-update --rollback` | Restaurer une sauvegarde |
| `nexora-drivers` | Pilote NVIDIA (GTX 16xx / RTX 20xx et plus récent) |
| `nexora-gaming` | Steam, Proton, GameMode, MangoHud, Gamescope (facultatif) |
| `nexora-firewall status` | État du pare-feu |
| `nexora-firewall allow 22/tcp` | Ouvrir un port (`deny` pour le refermer) |

Le pare-feu bloque les connexions entrantes et laisse sortir tout le trafic. Pour KDE Connect : `nexora-firewall allow 1714-1764/tcp` et `nexora-firewall allow 1714-1764/udp`.

Imprimantes : **Bienvenue dans NEXORA > Imprimantes**. Sur Lite et Standard, la page s'ouvre dans le navigateur ; se connecter avec son compte administrateur. Les modèles récents (AirPrint, IPP Everywhere) n'ont pas besoin de pilote. Certains anciens modèles, surtout HP, demandent un pilote du fabricant.

L'édition Full installe aussi le noyau `linux-lts`. Si le PC ne démarre plus après une mise à jour, choisir cette entrée dans le menu de démarrage.

Les sauvegardes prennent de la place : supprimer les anciennes dans Timeshift. Elles ne contiennent pas les fichiers personnels et ne remplacent pas une sauvegarde sur un autre disque.

## Dépôt de paquets NEXORA

`scripts/build-packages.sh` construit les paquets et `NEXORA_GPG_KEY=<empreinte> scripts/build-repo.sh` en fait un dépôt signé dans `out/repo`. Aucun dépôt n'est en ligne pour l'instant : il faut une clé de signature, à garder hors du dépôt git, et un hébergement public. Ensuite, sur un PC NEXORA : `nexora-repo https://adresse nexora.asc EMPREINTE`. Les signatures restent obligatoires.

## Portables, mémoire et firmware

- **Portable détecté** (`nexora-laptop`) : par la batterie d'abord, puis par le type de boîtier. L'installateur conseille alors de chiffrer le disque et de brancher le chargeur, et l'écran d'accueil ajoute une ligne « Ce portable ».
- **Sur batterie** : profil économie d'énergie, y compris avec un chargeur USB-C. Sur Lite et Standard, fermer l'écran met en veille.
- **Mémoire pleine** (Lite et Standard) : `earlyoom` ferme le plus gros programme avant que le PC se fige. Son travail non enregistré est perdu.
- **Firmware** (Standard et Full) : `nexora-firmware` cherche les mises à jour LVFS, seulement à la demande, et demande une confirmation.
- **Scanner** : Simple Scan sur Standard, Skanlite sur Full.

Non testé sur du vrai matériel : veille à la fermeture, mise à jour d'un firmware, scanner.
