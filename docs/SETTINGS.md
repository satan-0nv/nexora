# Paramètres

Une fenêtre pour régler l'OS, avec les catégories à gauche et une recherche. Elle est la même dans les 3 éditions, mais ne montre que ce qui existe sur ton bureau (XFCE ou Plasma).

```bash
nexora-settings-center              # la fenêtre
nexora-settings-center look         # directement à la page Apparence
nexora-settings list                # tous les réglages et leur valeur
nexora-settings set look.accent '#0078d4'
nexora-settings reset look.accent   # la valeur d'avant
nexora-settings export mes-reglages.nexora
nexora-settings import mes-reglages.nexora
```

## Ce qu'on peut changer

- **Styles complets** : NEXORA, comme Windows, comme macOS, léger. Un style change la barre, les couleurs et les boutons ; chaque morceau reste modifiable ensuite.
- **Apparence** : mode sombre, couleur principale, fond d'écran, thèmes, icônes, pointeur, polices.
- **Barre et menu** : place, taille, couleur, transparence, masquage, horloge, pourcentage de batterie, menu.
- **Fenêtres et effets** : boutons, focus, aimants, bureaux virtuels, ombres, animations.
- **Écran de connexion** : image ou couleur de fond, taille du texte, horloge ; avec XFCE, aussi les couleurs, la place de la fenêtre, la barre et la photo du compte.
- **Mode nuit** : des couleurs plus chaudes le soir, aux heures choisies ou selon le soleil. Sur Lite et Standard, `nexora-night` s'arrête tout seul quand le mode est éteint.
- **Bluetooth** : une fenêtre pour associer, connecter, faire confiance ou retirer un appareil, avec sa batterie (Lite et Standard ; Plasma a la sienne).
- **Le reste** : énergie, son, notifications, clavier, souris, programmes par défaut, programmes au démarrage, heure, verrouillage, accessibilité.

Pour ce qui demande plus de détails (plusieurs écrans, raccourcis clavier, pavé tactile), un bouton ouvre la fenêtre du bureau prévue pour ça.

## Retour en arrière

La valeur d'origine de chaque réglage est notée avant son premier changement. « Annuler » défait le dernier changement, « Tout remettre comme avant » les défait tous, sauf la disposition des barres, qui a son propre choix « Ma disposition précédente » sur XFCE.

Un profil enregistré ne contient ni le nom du PC, ni les mots de passe, ni le Wi-Fi. Chaque valeur d'un profil est vérifiée avant d'être appliquée : un fichier reçu de quelqu'un ne peut pas lancer de commande.

## Limites

- La couleur principale et certaines polices changent dans les programmes à leur prochaine ouverture.
- L'écran de démarrage (le logo) ne se règle pas encore ici.
- L'écran de connexion est celui de tout le PC : chaque changement demande le mot de passe d'un administrateur et se voit à la prochaine déconnexion. Il ne fait pas partie des profils enregistrés.
- Le mode nuit de Lite et Standard dépend de la carte graphique : certaines machines virtuelles ne savent pas teinter l'écran.

## L'écran de connexion, côté sécurité

Seul `nexora-login` tourne avec les droits administrateur. Il n'accepte que des mots connus, une couleur, ou le contenu d'une image JPEG ou PNG. Il n'ouvre jamais un fichier choisi par la personne : la fenêtre lit l'image avec les droits de la personne et n'envoie que son contenu.

```bash
nexora-login list
sudo nexora-login set color '#102030'
sudo nexora-login reset all
```

## Tests

- `tests/integration/settings.sh` ouvre un vrai bureau, change chaque réglage, le relit, puis le remet.
- `tests/integration/night.sh` lit la vraie table de couleurs de l'écran avant, pendant et après la nuit.
- `tests/integration/bluetooth.sh` pilote la fenêtre avec de faux appareils que le vrai noyau et le vrai service Bluetooth prennent pour des vrais. **Pas encore testé avec un vrai casque.**
