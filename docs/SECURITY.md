# NEXORA Security

Une fenêtre (`nexora-security-center`) et un outil en ligne de commande (`nexora-security`) qui vérifient les protections du PC, expliquent ce qui ne va pas et proposent une correction. Il n'y a ni télémétrie, ni service permanent, ni analyse en continu.

**Aucun outil ne peut garantir qu'un PC est sûr.** NEXORA Security écrit « Rien à signaler », jamais « PC sécurisé ». Ce qui n'a pas pu être vérifié est affiché « Non vérifié », pas « Normal ».

## Ce qui est vérifié

| Point | Comment |
|---|---|
| Pare-feu | Les règles réellement chargées dans le noyau, pas l'état du service. Si le pare-feu est éteint, les programmes joignables depuis le réseau sont listés. |
| Mises à jour | La date de la dernière mise à jour complète, et si un redémarrage manque. |
| Origine des logiciels | La signature des paquets est obligatoire pour chaque dépôt ; les dépôts ajoutés et les paquets hors dépôt sont signalés. |
| Comptes | Compte sans mot de passe, second compte avec tous les droits, `sudo` sans mot de passe. |
| Chiffrement du disque | Les couches réelles sous `/` et `/home`. |
| AppArmor | Actif ou non, nombre de profils appliqués, actions refusées. |
| Services | Services en panne. |
| Mots de passe refusés | Nombre sur 7 jours. Les noms ne sont pas affichés : on tape parfois son mot de passe à la place du nom. |
| Secure Boot | État donné par le PC. |
| Appareils USB | Nombre d'appareils branchés. Rien n'est bloqué. |

Cette lecture demande les droits d'administrateur, mais pas de mot de passe à la personne assise devant le PC : une règle polkit n'autorise que `nexora-security status`, qui ne change rien. Toute modification demande le mot de passe.

## Outils

```bash
nexora-security status                   # l'état, point par point
nexora-security updates                  # mises à jour et failles connues (arch-audit)
nexora-security integrity                # fichiers du système modifiés
nexora-security scan ~/Téléchargements   # antivirus, ne supprime rien
nexora-security antivirus install        # ClamAV et ses signatures, environ 400 Mo
nexora-security firewall allow 22/tcp    # ouvre un port
nexora-security apparmor on              # au prochain démarrage
nexora-security usb on                   # bloque les clés USB inconnues
nexora-security usb                      # clés branchées et autorisées
nexora-security usb allow CLE            # autorise une clé branchée
nexora-security alerts                   # alertes des 7 derniers jours
nexora-security alerts off               # plus d'alertes sur le bureau
```

- **Antivirus** : ClamAV n'est pas dans les ISO. Il s'installe sur demande, n'analyse que ce que tu choisis et ne supprime jamais rien. L'analyse demande environ 1,3 Go de mémoire libre : elle est refusée en dessous. Un virus récent peut lui échapper.
- **Fichiers du système** : compare chaque fichier avec ce que son paquet a installé. Ces informations sont sur le PC : un pirate qui a tous les droits pourrait les changer aussi.
- **AppArmor** : éteint par défaut. Une fois activé, il applique les profils fournis par Arch ; celui d'OpenVPN reste en observation, car il ne connaît pas les dossiers du VPN. Le menu de démarrage garde une entrée de secours sans AppArmor. Retour en arrière : `nexora-security apparmor off`.

## Clés USB

Éteint par défaut. Une fois allumé, NEXORA coupe la partie « stockage » de tout appareil USB inconnu dès qu'il est branché. Une règle udev appelle l'outil à ce moment-là : aucun programme ne tourne en permanence.

- **Le clavier ne peut pas être bloqué** : seul le stockage est coupé. Si une clé se cache dans un clavier, les touches marchent et la clé non.
- **Ce qui est branché au moment d'allumer le blocage reste autorisé**, et un disque en cours d'utilisation n'est jamais coupé.
- Une clé est reconnue par son modèle et son numéro de série. Sans numéro de série, toutes les clés du même modèle passent.

Limites : une clé fabriquée exprès peut copier l'identité d'une clé autorisée, ou se faire passer pour un clavier et taper des commandes ; ce blocage ne l'arrête pas. Le noyau voit la clé un court instant avant la coupure. Les téléphones et les appareils photo ne sont pas concernés.

## Alertes en direct

Un petit programme, sans droit particulier, attend dans la session et affiche une notification quand :

- une clé USB est bloquée ;
- 5 mots de passe sont refusés en 10 minutes, ou un compte est bloqué quelques minutes ;
- le pare-feu s'éteint ;
- AppArmor refuse une action (une fois par heure et par programme) ;
- un compte ou un administrateur est ajouté.

Il lit le journal du système : rien n'est envoyé, rien n'est enregistré en plus. Les noms tapés avec un mauvais mot de passe ne sont jamais affichés. Seul un administrateur (groupe `wheel`) peut lire ce journal ; pour les autres comptes, l'outil le dit.

Limites : des règles de pare-feu effacées à la main ne déclenchent pas d'alerte, mais la vérification les voit. Un pirate qui a tous les droits peut couper les alertes.

## Tests

`tests/integration/security.sh` abîme les protections d'un système jetable une par une (pare-feu vidé, signatures coupées, compte sans mot de passe, octet changé dans un programme…) et vérifie que l'outil le voit. `boot_vm.py` vérifie un NEXORA fraîchement installé dans une machine virtuelle, active AppArmor, redémarre et contrôle que tout démarre.

## Pas encore fait

- Secure Boot : NEXORA ne démarre pas encore quand il est activé.
- Essais sur de vrais PC.
