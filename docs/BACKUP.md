# Sauvegarde et points de retour

Deux outils, pour deux problèmes différents :

| | Sauvegarde | Points de retour |
|---|---|---|
| Garde quoi ? | **Tes documents** | **Le système** et les logiciels |
| Où ? | Un autre disque | Le disque du PC |
| Sert quand ? | Disque en panne, PC volé, fichier effacé | Mise à jour ratée, réglage qui casse tout |
| Se lance | Dès que le disque est branché, ou à la main | Tout seul avant chaque changement de logiciels |

L'un ne remplace pas l'autre : un point de retour part avec le disque du PC.

## Sauvegarde des documents

**Paramètres > Mises à jour > Sauvegarde des documents**, ou « Sauvegarde » dans le menu.

1. Branche un disque dur ou une clé USB. Rien n'y est effacé : la sauvegarde va dans son propre dossier.
2. Choisis avec ou sans mot de passe. Avec un mot de passe, la copie est chiffrée. **Il n'existe aucun moyen de l'ouvrir sans lui** : note-le ailleurs que sur ce PC.
3. « Sauvegarder maintenant ». La première fois est longue ; ensuite, seul ce qui a changé est copié.

Le PC se souvient du disque : quand il est branché, une nouvelle version se fait toute seule, et un message dit quand c'est fini. Les anciennes versions deviennent plus rares avec le temps (5 dernières, 14 jours, 8 semaines, 24 mois, 10 ans).

« Retrouver des fichiers… » montre chaque version, dossier par dossier. Un fichier retrouvé va dans un nouveau dossier « Restauré le… » : rien n'est jamais écrasé.

```bash
nexora-backup status              # où en est la sauvegarde
nexora-backup run                 # maintenant
nexora-backup versions
nexora-backup check               # relit la sauvegarde
```

Le travail est fait par [restic](https://restic.net), un format ouvert et connu : la sauvegarde se lit aussi sans NEXORA. Aucun service ne tourne en permanence, et rien n'est envoyé sur internet.

**Mot de passe gardé sur le PC** : pour sauvegarder tout seul, il est rangé dans un fichier que seule ta session peut lire. Il protège donc le disque externe (perdu, volé), pas contre quelqu'un qui a déjà ouvert ta session.

## Points de retour

Pour les installations faites avec l'option **« Pouvoir revenir en arrière au démarrage »** (cochée d'avance sur Standard et Full). Le système est alors sur Btrfs, séparé de tes documents.

- Avant chaque changement de logiciels, un point de retour est créé. Les 5 derniers sont gardés ; ceux que tu crées à la main ne partent jamais tout seuls.
- **Le PC ne démarre plus ?** Dans le menu de démarrage, choisis « Revenir en arrière », puis une date. Chaque état démarre avec son propre noyau. C'est un essai : rien n'est encore changé. Si tout va bien, la fenêtre propose de le **garder** ; sinon, un simple redémarrage remet tout comme avant.
- **Le PC démarre ?** « Points de retour » dans le menu > **Revenir…**

Ce qui revient en arrière : le système, les logiciels, les comptes et leurs mots de passe, les Wi-Fi enregistrés. Ce qui ne change pas : le dossier personnel de chacun, les journaux. L'état d'avant est toujours gardé : on peut revenir sur un retour.

```bash
nexora-snapshots list
sudo nexora-snapshots create "avant mes essais"
sudo nexora-snapshots back 20261225-001530
```

Une coupure de courant pendant un retour ne casse rien : les noyaux de l'état choisi sont préparés à côté, puis tout change d'un coup.

Sur un disque ext4 (Lite, ou NEXORA installé avant cette option), `nexora-update` utilise Timeshift comme avant.

## Tests

- `tests/integration/backup.sh` : un vrai noyau et de vraies clés USB virtuelles (ext4, exFAT, NTFS), branchées et débranchées en plein travail ; sauvegarde coupée, disque plein, fichier abîmé, mauvais mot de passe, et la fenêtre.
- `tests/integration/beside.sh` : un PC virtuel dont le système est détruit exprès, qui repart d'un point de retour choisi au clavier dans le menu, le garde, change de noyau, puis perd le courant au milieu d'un retour.

**Pas encore testé** : plusieurs mois d'usage, un très gros disque, un vrai PC.
