# Installation et premier démarrage

> L'installation est testée en CI : assistant avec des réponses simulées, partitions, chiffrement et chargeur de démarrage sur un disque virtuel, bureau dans un conteneur. Le premier démarrage d'un système installé ne l'est pas : essaie d'abord dans une machine virtuelle et sauvegarde tes données.

1. Démarrer l'ISO de l'édition voulue et ouvrir **Installer NEXORA Linux**.
2. Répondre aux écrans, un par un (**Retour** permet de corriger) :
   - **Langue** ;
   - **Clavier** : il est activé tout de suite, avec une case pour l'essayer. Les mots de passe sont donc tapés avec lui ;
   - **Réseau** : l'écran ne s'affiche que sans connexion internet, car les logiciels sont téléchargés ;
   - **Nom du PC**, **Compte** administrateur et **Fuseau horaire** ;
   - **Logiciels** : bureautique, mail, photo, vidéo, jeux... Ce qui n'est pas coché n'est ni téléchargé ni installé ;
   - **Disque** : effacé en entier, ou seulement son **espace libre**, à côté de Windows (plus bas). Le disque de l'ISO, les disques utilisés et ceux de moins de 20 Gio ne sont pas proposés ;
   - **Options** : chiffrement, et retour en arrière au démarrage (Standard et Full) ;
   - **Résumé** : rien ne change sur le disque avant d'avoir coché la case de confirmation.
3. Attendre la fin, puis redémarrer sans l'ISO.

Le disque reçoit une partition de démarrage de 1 Gio et une partition système ext4, ou bien 2 Gio et Btrfs avec le retour en arrière. Il démarre sur les PC BIOS et UEFI. Secure Boot doit être désactivé. **Sans le mot de passe d'un disque chiffré, ses données sont perdues** : note-le en lieu sûr.

Si la connexion coupe pendant l'installation du bureau, l'assistant propose de réessayer sans tout recommencer.

### À côté de Windows

NEXORA ne prend que l'espace qui n'appartient à personne : c'est à Windows de le libérer, l'installateur ne réduit jamais ses partitions.

1. **Sauvegarde tes documents** sur un autre disque. Un changement de partitions n'est jamais sans risque.
2. Si BitLocker est actif, note ta clé de récupération (compte Microsoft, page « Clés de récupération BitLocker ») : Windows peut la demander une fois.
3. Dans Windows : clic droit sur **Démarrer** > **Gestion des disques** > clic droit sur **C:** > **Réduire le volume**. Laisse au moins 22 Gio non alloués, 60 Gio pour être à l'aise.
4. Désactive le **démarrage rapide** de Windows (Options d'alimentation), pour qu'il ferme vraiment ses disques.
5. Démarre la clé USB en mode **UEFI** et choisis « À côté de l'autre système ».

L'installateur ajoute deux partitions dans cet espace, la sienne pour démarrer comprise, et vérifie que toutes les autres sont restées à leur place. Si l'installation échoue, il retire ces deux-là et rend l'espace libre. Au démarrage, le menu propose NEXORA et Windows ; NEXORA règle son horloge comme Windows, pour que les deux donnent la même heure.

Si le PC démarre directement sur Windows, par exemple après une grosse mise à jour : choisis **NEXORA** dans le menu de démarrage du PC (F9, F12, Échap... selon la marque).

Testé en CI avec un faux Windows : partitions identiques à l'octet près, échec et abandon, démarrage des deux systèmes. **Pas encore testé avec un vrai Windows.**

### Choisir les partitions soi-même

`nexora-install --text`, dans un terminal, demande le clavier puis lance `archinstall`. Choisir un utilisateur administrateur (sudo) et laisser **Profile** vide : NEXORA installe son bureau ensuite. Après une coupure : `nexora-install --resume`.

## Outils du système installé

| Commande | Rôle |
|---|---|
| `nexora-welcome` | Écran de bienvenue, accès à tous les outils |
| `nexora-settings-center` | Paramètres : tous les réglages dans une fenêtre |
| `nexora-customize` | Barres, couleurs, effets (éditions XFCE) |
| `nexora-language fr` | Langue et clavier (`--list` pour les choix) |
| `nexora-update` | Point de retour, puis mise à jour |
| `nexora-update --check` | Lister les mises à jour, sans rien changer |
| `nexora-update --rollback` | Revenir à un point de retour |
| `nexora-snapshots-center` | Points de retour du système |
| `nexora-backup-center` | Copie des documents sur un autre disque |
| `nexora-splash on\|off` | Écran de démarrage |
| `nexora-drivers` | Pilote NVIDIA (GTX 16xx / RTX 20xx et plus récent) |
| `nexora-gaming` | Steam, Proton, GameMode, MangoHud, Gamescope (facultatif) |
| `nexora-firewall status` | État du pare-feu |
| `nexora-firewall allow 22/tcp` | Ouvrir un port (`deny` pour le refermer) |

Le pare-feu bloque les connexions entrantes et laisse sortir tout le trafic. Pour relier un téléphone avec KDE Connect (Full) : **Centre de sécurité > Téléphone (KDE Connect) > Autoriser**, ou `nexora-firewall allow kdeconnect` (`deny kdeconnect` pour refermer).

Imprimantes : **Bienvenue dans NEXORA > Imprimantes**. Sur Lite et Standard, la page s'ouvre dans le navigateur ; se connecter avec son compte administrateur. Les modèles récents (AirPrint, IPP Everywhere) n'ont pas besoin de pilote. Standard et Full ont aussi des pilotes pour beaucoup de modèles plus anciens (Gutenprint et Foomatic). Certains HP demandent en plus le paquet `hplip`.

Les éditions Standard et Full installent aussi le noyau de secours `linux-lts`. Si le PC ne démarre plus après une mise à jour : **Advanced options** dans le menu de démarrage, puis l'entrée **linux-lts**. Sur un NEXORA Standard installé avant cet ajout : `sudo pacman -S linux-lts`, puis `sudo grub-mkconfig -o /boot/grub/grub.cfg`.

Points de retour et copie des documents sont deux choses différentes : voir [docs/BACKUP.md](BACKUP.md).

## Mises à jour à distance

Les paquets NEXORA sont dans un dépôt signé, publié sur GitHub (version `packages`). Un PC installé avec une ISO qui contient la clé publique l'utilise déjà ; `nexora-update` met donc à jour Arch et NEXORA ensemble. Pour l'ajouter à un PC plus ancien : `nexora-repo`. Les signatures restent obligatoires.

Pour publier une mise à jour, une fois les tests réussis : pousser le commit sur la branche `updates`. GitHub construit les paquets, les signe, les publie, puis met à jour un système d'essai depuis le dépôt. La clé privée est un secret de l'environnement `updates` ; elle n'est jamais dans le dépôt git.

## Écran de démarrage

Échap affiche les messages de démarrage. Si l'écran reste noir, choisis **Advanced options**, puis une entrée **recovery mode** dans le menu GRUB : même système, sans écran de démarrage. `nexora-splash off` le désactive pour de bon.

## Portables, mémoire et firmware

- **Portable détecté** (`nexora-laptop`) : par la batterie d'abord, puis par le type de boîtier. L'installateur conseille alors de chiffrer le disque et de brancher le chargeur, et l'écran d'accueil ajoute une ligne « Ce portable ».
- **Sur batterie** : profil économie d'énergie, y compris avec un chargeur USB-C. Sur Lite et Standard, fermer l'écran met en veille.
- **Batterie** : le pourcentage est écrit à côté de l'icône, ou sur elle avec Full. Pour le changer : **Paramètres > Barre et menu > Batterie**. Une machine virtuelle QEMU n'a pas de batterie : l'icône n'y apparaît donc pas, même sur un portable.
- **Mémoire pleine** : `earlyoom` ferme le plus gros programme avant que le PC se fige. Son travail non enregistré est perdu.
- **Firmware** (Standard et Full) : `nexora-firmware` cherche les mises à jour LVFS, seulement à la demande, et demande une confirmation.
- **Scanner** : Simple Scan sur Standard, Skanlite sur Full.

Non testé sur du vrai matériel : veille à la fermeture, mise à jour d'un firmware, scanner.
