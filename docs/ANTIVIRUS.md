# NEXORA Antivirus

NEXORA Antivirus protège de deux façons : il cherche les **virus connus**, et il surveille depuis le noyau **ce que font les programmes**, pour arrêter aussi ceux que personne ne connaît encore. Il ne supprime jamais rien tout seul.

Les signatures des virus connus viennent de [ClamAV](https://www.clamav.net), un antivirus libre. NEXORA ajoute la fenêtre, le bouclier dans le noyau, l'analyse rapide, la quarantaine, la surveillance des téléchargements et la recherche de programmes suspects au démarrage. Les antivirus du commerce (Avira, etc.) ne sont pas libres : rien ici ne vient d'eux.

![NEXORA Antivirus sur Standard et Full : un programme qui abîmait des fichiers est en pause](images/bouclier.png)

Sur Lite, une fenêtre plus légère fait la même chose avec dix fois moins de mémoire :

![La fenêtre légère : deux fichiers suspects, puis mis en quarantaine](images/antivirus.png)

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

Quand le bouclier est allumé, un fichier reconnu comme virus est aussi **refusé par le noyau** : il ne peut plus être lancé, même avant la quarantaine.

## Le bouclier : ce que font les programmes

Éteint au départ. Il s'allume avec l'interrupteur « Ce que font les programmes », et demande le mot de passe administrateur. Il ne dépend pas de ClamAV.

| Comportement | Ce que fait NEXORA |
| --- | --- |
| Un programme rend 8 documents illisibles en moins de 30 secondes (rançongiciel) | Mis en pause |
| Un programme inconnu lit tes mots de passe ou tes clés, puis veut contacter Internet | Connexion refusée par le noyau, puis mis en pause |
| Une ligne de commande est reliée à une autre machine | Mise en pause |
| Un fichier que l'analyse a reconnu comme virus est lancé | Refusé par le noyau |
| Un programme qui n'existe pas sur le disque contacte Internet | Signalé |
| Un programme inconnu s'ajoute au démarrage de la session | Signalé |
| Un pilote qui ne vient pas du système entre dans le noyau | Signalé |

Un programme en pause garde tout en mémoire mais ne fait plus rien. Une notification s'affiche, et la fenêtre propose deux choix : **l'arrêter**, ou **le laisser repartir** si c'est toi qui l'as lancé (mot de passe demandé). Tant que tu ne choisis pas, il attend.

### Comment ça marche

- **Dans le noyau** : de petits programmes eBPF en C ([`shield.bpf.c`](../apps/shield/shield.bpf.c)). Le noyau les vérifie avant de les accepter : une erreur les fait refuser, elle ne fait pas planter le PC. Ce n'est pas un module, donc rien à recompiler quand Arch change de noyau.
- **Le moteur** : un service en C++ ([`judge.cpp`](../apps/shield/judge.cpp) décide, [`serve.cpp`](../apps/shield/serve.cpp) agit). Le noyau lui dit quel programme ouvre, renomme ou supprime quoi ; il ne lit que quelques milliers d'octets des documents modifiés, pour savoir s'ils sont devenus illisibles.
- **La fenêtre** : Tauri sur Standard et Full, une fenêtre GTK plus légère sur Lite. Aucune des deux n'a de droits : elles passent des ordres à `nexora-shield`, choisis dans une liste fermée.

Rien n'est envoyé sur Internet. Si le service plante, systemd le relance, les programmes normaux continuent et ceux qui étaient en pause le restent.

### Mesures

Dans une machine virtuelle de GitHub, avec les deux noyaux d'Arch :

| Mesure | Résultat |
| --- | --- |
| Temps ajouté à chaque ouverture de fichier | moins de 0,5 microseconde |
| Mémoire du moteur | 19 Mo |
| Faux rançongiciel sur 400 documents | 382 sauvés |
| Le même, avec un petit programme par fichier, sur 200 documents | 186 sauvés |
| Travail normal (archives, copies chiffrées, Git) | aucune alerte |

Un vrai rançongiciel peut aller plus vite que celui du test.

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

nexora-shield on                         # allume le bouclier (ou : off)
nexora-shield list                       # ce qu'il a vu, avec un numéro
nexora-shield stop NUMÉRO                # arrête un programme en pause
sudo nexora-shield allow NUMÉRO          # le laisse repartir
```

Codes de sortie : `0` rien trouvé, `6` fichier suspect, `3` antivirus ou signatures absents, `7` pas assez de mémoire.

## Limites

- **Aucun antivirus ne voit tout.** Un virus récent, rare ou bien caché peut passer. Les mises à jour du système et les logiciels des dépôts officiels protègent davantage.
- ClamAV connaît surtout des virus Windows. Il évite de les transmettre, mais ils ne marchent pas sur NEXORA.
- Il se trompe parfois : vérifie d'où vient un fichier avant de le supprimer.
- La surveillance des téléchargements ne couvre que ce dossier.
- **Le bouclier arrête un rançongiciel après une dizaine de documents abîmés, pas avant le premier.** Seule une sauvegarde sur un disque débranché protège tout.
- Un programme qui abîme très lentement tes fichiers, ou qui passe par un autre programme connu, peut lui échapper. Les disques du réseau et ceux montés par FUSE (certains NTFS) ne sont pas suivis.
- Il peut mettre en pause un programme honnête, par exemple un outil qui chiffre beaucoup de documents d'un coup : c'est pour ça qu'il demande au lieu de décider. Les quelques fichiers qu'il traitait à cet instant peuvent être à refaire.
- Un programme qui ne vit que quelques millièmes de seconde peut être fini avant d'être reconnu : il n'est alors pas signalé.
- Un pirate qui a déjà tous les droits peut mentir à l'antivirus.

## Ce qui est testé

`tests/integration/antivirus.sh` installe les vraies signatures dans un conteneur jetable, trouve le fichier de test EICAR, met en quarantaine, restaure, supprime, attrape un faux virus au moment de son téléchargement et manipule la fenêtre. Aucun vrai virus n'est utilisé.

`tests/integration/shield.sh` démarre une machine virtuelle avec le vrai noyau d'Arch, puis avec le noyau de secours (LTS). Il y lance un faux rançongiciel, un faux voleur de mots de passe et un faux accès à distance, vérifie qu'ils sont mis en pause, et que le travail normal (copier, compresser, compiler, enregistrer) ne déclenche rien.

`tests/integration/window.sh` ouvre la fenêtre Tauri sur un écran virtuel, lit ce qui s'affiche et clique sur les vrais boutons.
