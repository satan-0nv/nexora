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
```

- **Antivirus** : ClamAV n'est pas dans les ISO. Il s'installe sur demande, n'analyse que ce que tu choisis et ne supprime jamais rien. L'analyse demande environ 1,3 Go de mémoire libre : elle est refusée en dessous. Un virus récent peut lui échapper.
- **Fichiers du système** : compare chaque fichier avec ce que son paquet a installé. Ces informations sont sur le PC : un pirate qui a tous les droits pourrait les changer aussi.
- **AppArmor** : éteint par défaut. Une fois activé, il applique les profils fournis par Arch ; celui d'OpenVPN reste en observation, car il ne connaît pas les dossiers du VPN. Le menu de démarrage garde une entrée de secours sans AppArmor. Retour en arrière : `nexora-security apparmor off`.

## Tests

`tests/integration/security.sh` abîme les protections d'un système jetable une par une (pare-feu vidé, signatures coupées, compte sans mot de passe, octet changé dans un programme…) et vérifie que l'outil le voit. `boot_vm.py` vérifie un NEXORA fraîchement installé dans une machine virtuelle, active AppArmor, redémarre et contrôle que tout démarre.

## Pas encore fait

- Alertes pendant l'utilisation et historique (Security Monitor).
- Contrôle des appareils USB (USBGuard) : un mauvais réglage bloquerait le clavier.
- Secure Boot : NEXORA ne démarre pas encore quand il est activé.
- Essais sur de vrais PC.
