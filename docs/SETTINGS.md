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
- **Barre et menu** : place, taille, couleur, transparence, masquage, horloge, menu.
- **Fenêtres et effets** : boutons, focus, aimants, bureaux virtuels, ombres, animations.
- **Le reste** : énergie, son, notifications, clavier, souris, programmes par défaut, programmes au démarrage, heure, verrouillage, accessibilité.

Pour ce qui demande plus de détails (plusieurs écrans, raccourcis clavier, pavé tactile), un bouton ouvre la fenêtre du bureau prévue pour ça.

## Retour en arrière

La valeur d'origine de chaque réglage est notée avant son premier changement. « Annuler » défait le dernier changement, « Tout remettre comme avant » les défait tous, sauf la disposition des barres, qui a son propre choix « Ma disposition précédente » sur XFCE.

Un profil enregistré ne contient ni le nom du PC, ni les mots de passe, ni le Wi-Fi. Chaque valeur d'un profil est vérifiée avant d'être appliquée : un fichier reçu de quelqu'un ne peut pas lancer de commande.

## Limites

- La couleur principale et certaines polices changent dans les programmes à leur prochaine ouverture.
- L'écran de connexion et l'écran de démarrage ne se règlent pas encore ici.
- Le mode nuit n'existe que dans l'édition Full.

## Tests

`tests/integration/settings.sh` ouvre un vrai bureau, change chaque réglage, le relit, puis le remet.
