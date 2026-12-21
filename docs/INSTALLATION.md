# Installation et premier démarrage

1. Démarrer l'ISO NEXORA en machine virtuelle avant de l'utiliser sur une vraie machine.
2. Dans le bureau XFCE live, ouvrir **Install NEXORA Linux**.
3. L'assistant `archinstall` s'ouvre dans un terminal. Choisir le diskue, le système de fichiers, la langue, le fuseau horaire, le réseau, le compte utilisateur et le chargeur de démarrage avec attention. Dans **Profile**, choisir **Desktop → XFCE4**. Dans **Additional packages**, ajouter `firefox thunar mousepad xfce4-terminal file-roller ristretto xfce4-screenshooter evince galculator parole pavucontrol xfce4-taskmanager thunar-archive-plugin git power-profiles-daemon`.
4. Vérifier deux fois le disque cible : l'installation peut effacer les partitions sélectionnées.
5. Redémarrer sur le système installé et vérifier le réseau, l'audio, le GPU et les mises à jour.

Firefox, les applications XFCE par défaut, Git et XFCE sont prévus dans l'image live. L'assistant ne copie pas automatiquement tous les paquets du système live vers le système installé : il faut donc sélectionner XFCE4 et la liste de paquets ci-dessus. Vérifier le résumé avant de confirmer l'installation.

## Profils d'énergie après installation

Après avoir ajouté `power-profiles-daemon` dans `archinstall`, activer son service sur le système installé :

```bash
sudo systemctl enable --now power-profiles-daemon.service
powerprofilesctl list
powerprofilesctl set balanced
```

Tu peux remplacer `balanced` par `performance` ou `power-saver` lorsque le matériel expose ces profils. Le menu **NEXORA Performance** de l'ISO live permet aussi un réglage temporaire ; le basculement automatique en fonction du secteur n'est pas encore implémenté pour le système installé.
