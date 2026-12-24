# NEXORA Antivirus

NEXORA Antivirus cherche les virus connus, montre où ils sont et les met de côté **quand tu le demandes**. Il ne supprime jamais rien tout seul.

Le moteur et les signatures viennent de [ClamAV](https://www.clamav.net), un antivirus libre. NEXORA ajoute la fenêtre, l'analyse rapide, la quarantaine, la surveillance des téléchargements et la recherche de programmes suspects au démarrage. Les antivirus du commerce (Avira, etc.) ne sont pas libres : rien ici ne vient d'eux.

![NEXORA Antivirus : deux fichiers suspects, puis mis en quarantaine](images/antivirus.png)

## Installation

ClamAV n'est pas dans les ISO. Ouvre **NEXORA Antivirus**, puis « Installer l'antivirus » : environ 400 Mo sont téléchargés. Les signatures sont ensuite mises à jour chaque jour ; un interrupteur permet de l'arrêter.

## Analyses

| Analyse | Ce qui est lu |
| --- | --- |
| Rapide | Téléchargements, bureau, dossiers temporaires, programmes lancés avec la session, et ceux qui tournent sans venir d'un paquet du système |
| Complète | Tous les fichiers que tu peux lire. Peut durer plus d'une heure |
| Choisie | Des fichiers, un dossier ou une clé USB, aussi par clic droit dans le gestionnaire de fichiers |

- Une analyse demande environ **1,3 Go de mémoire libre** : en dessous, elle est refusée plutôt que de bloquer le PC.
- Les fichiers qui n'ont pas pu être lus sont comptés et signalés. Ceux de plus de 500 Mo ne sont pas analysés.
- Pour l'analyse rapide et complète, NEXORA regarde aussi ce qui se lance tout seul : un programme téléchargé et exécuté dans la même ligne, rangé dans `/tmp`, ou qui se glisse dans les autres. C'est un avertissement, pas une preuve.

## Quarantaine

Un fichier mis en quarantaine quitte sa place, ne peut plus être ouvert ni lancé, et n'est lisible que par toi. Tu peux le remettre exactement où il était (il ne sera alors plus signalé) ou le supprimer pour de bon.

Les fichiers du système sont refusés : en déplacer un pourrait empêcher le PC de démarrer. S'il vient d'un paquet, il faut réinstaller ce paquet.

## Téléchargements

Éteinte au départ. Une fois allumée, la surveillance lit chaque nouveau fichier du dossier de téléchargements, une seule fois, quand il est complet. Les photos, la musique et les films sont ignorés, d'après leur contenu et non leur nom. Si un virus est reconnu, une notification propose la quarantaine.

Entre deux téléchargements, elle attend sans garder les signatures en mémoire.

## En ligne de commande

```bash
nexora-antivirus status                  # signatures, surveillance, quarantaine
nexora-antivirus scan quick              # ou : full, ou des fichiers et dossiers
nexora-antivirus starts                  # programmes suspects lancés tout seuls
nexora-antivirus keep FICHIER            # met en quarantaine
nexora-antivirus quarantine              # ce qui est de côté, avec un numéro
nexora-antivirus restore NUMÉRO          # ou : erase NUMÉRO
nexora-antivirus guard on                # surveille les téléchargements
nexora-antivirus daily off               # plus de mise à jour chaque jour
```

Codes de sortie : `0` rien trouvé, `6` fichier suspect, `3` antivirus ou signatures absents, `7` pas assez de mémoire.

## Limites

- **Aucun antivirus ne voit tout.** Un virus récent, rare ou bien caché peut passer. Les mises à jour du système et les logiciels des dépôts officiels protègent davantage.
- ClamAV connaît surtout des virus Windows. Il évite de les transmettre, mais ils ne marchent pas sur NEXORA.
- Il se trompe parfois : vérifie d'où vient un fichier avant de le supprimer.
- La surveillance ne couvre que le dossier de téléchargements, et ne bloque pas l'ouverture d'un fichier.
- Un pirate qui a déjà tous les droits peut mentir à l'antivirus.

## Ce qui est testé

`tests/integration/antivirus.sh` installe les vraies signatures dans un conteneur jetable, trouve le fichier de test EICAR, met en quarantaine, restaure, supprime, attrape un faux virus au moment de son téléchargement et manipule la fenêtre. Aucun vrai virus n'est utilisé.
