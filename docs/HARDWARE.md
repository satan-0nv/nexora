# Matériel et compatibilité

## Cible de départ

- Architecture : x86_64 / amd64.
- Démarrage ISO : BIOS legacy et UEFI via le profil Archiso releng.
- CPU : microcodes Intel et AMD fournis par le profil releng officiel.
- Graphique : Mesa, Vulkan Intel, Vulkan Radeon et Vulkan Nouveau ; le pilote générique modesetting de Xorg est privilégié.
- Firmware : `linux-firmware` et firmwares associés du profil releng.
- Réseau : NetworkManager, iwd et utilitaires Bluetooth.

## Limites connues

- ARM64, RISC-V et autres architectures ne sont pas ciblés par cette version.
- Les GPU NVIDIA récents peuvent nécessiter le pilote propriétaire correspondant au GPU et au noyau installés. Il n'est pas préinstallé dans cette image afin d'éviter de sélectionner un pilote incompatible.
- Certains portables hybrides demandent une configuration spécifique pour le basculement iGPU/dGPU.
- Wi-Fi, audio, lecteurs d'empreintes et périphériques OEM peuvent nécessiter du firmware ou des services supplémentaires.
- Les profils d'énergie exposés par `power-profiles-daemon` dépendent du firmware, du noyau et du matériel. Le mode « automatique » de l'environnement live choisit le profil au démarrage ou lorsqu'on le relance ; il ne promet pas encore un basculement dynamique à chaque branchement secteur dans le système installé.

## Politique de performances

NEXORA évite les paramètres agressifs universels (désactivation de mitigations CPU, overclocking, suppression de services de sécurité ou réglages thermiques forcés). XFCE et le pilote graphique modesetting standard constituent le point de départ. Le gestionnaire d'énergie permet de choisir un profil sans imposer une fréquence CPU ou une tension fixe.
