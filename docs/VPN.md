# NEXORA VPN

NEXORA VPN connecte le PC à un serveur **que tu as déjà** : celui d'un fournisseur, de ton travail ou le tien. NEXORA ne fournit aucun serveur et n'en recommande aucun.

Il s'appuie sur NetworkManager, WireGuard et OpenVPN. Il n'invente aucun chiffrement.

![Fenêtre NEXORA VPN : connecté, puis Internet bloqué](images/vpn.png)

## Utilisation

Dans le menu, ouvre **NEXORA VPN**, puis importe le fichier donné par ton fournisseur (`.conf` pour WireGuard, `.ovpn` pour OpenVPN).

| Commande | Effet |
| --- | --- |
| `sudo nexora-vpn import fichier.conf...` | Importe un ou plusieurs profils |
| `sudo nexora-vpn up NOM` / `sudo nexora-vpn down` | Connecte / déconnecte |
| `nexora-vpn up --fastest` | Mesure tous les serveurs et connecte le plus proche |
| `nexora-vpn speed` | Montre le délai de chaque serveur |
| `nexora-vpn status` | Montre l'état réel et la durée |
| `sudo nexora-vpn check` | Cherche une fuite IPv4, IPv6 ou DNS |
| `sudo nexora-vpn auto NOM on` | Connecte dès qu'il y a du réseau |
| `sudo nexora-vpn trust on` / `off` | Fait confiance au réseau actuel, ou plus |
| `sudo nexora-vpn rename NOM NOUVEAU` | Change le nom d'un profil |
| `sudo nexora-vpn protect on` / `off` | Active / coupe le blocage sans VPN |
| `sudo nexora-vpn protect on --lan` | Blocage, mais imprimante et partages du réseau local permis |
| `nexora-vpn ip` | Demande l'adresse publique à icanhazip.com, seulement quand tu le demandes |

## Blocage sans VPN (« Kill Switch »)

Quand il est actif, rien ne sort du PC hors du tunnel : ni IPv4, ni IPv6, ni DNS. Restent permis ce qu'il faut pour rejoindre le réseau (DHCP, découverte des voisins) et l'adresse du serveur VPN.

- Il reste fermé si le serveur tombe, si tu te déconnectes, si tu changes de réseau et après un redémarrage.
- **Tant qu'il est actif et que le VPN est coupé, il n'y a pas d'Internet.** C'est voulu. `sudo nexora-vpn protect off` le retire.
- L'adresse du serveur est retenue au moment de l'activation. Si le fournisseur change cette adresse, coupe le blocage, reconnecte-toi, puis réactive-le.
- Un Wi-Fi d'hôtel avec page de connexion ne s'ouvrira pas : coupe le blocage le temps de t'identifier.

## Réseaux de confiance

Chez toi, tu n'as peut-être pas besoin du VPN ; dans un café, si. Mets ton VPN en « Automatique », puis allume **Réseau de confiance** quand tu es à la maison : le VPN reste coupé sur ce réseau et se connecte sur tous les autres.

- Un Wi-Fi sans mot de passe est refusé : n'importe qui peut en ouvrir un du même nom.
- Un réseau par câble vaut pour toutes les prises où NetworkManager utilise le même profil.
- Le blocage sans VPN passe avant : s'il est actif, le VPN est nécessaire partout.

## Serveur le plus rapide

La mesure est un simple « ping » vers chacun de tes serveurs : elle donne la distance, pas le débit. Un serveur peut refuser d'y répondre et marcher quand même ; il passe alors en dernier. La mesure se fait VPN coupé, et n'est pas possible quand le blocage est actif.

## Fichiers et droits

- Les clés et mots de passe sont dans `/etc/NetworkManager/`, lisibles par `root` seulement.
- Les commandes contenues dans un profil (`PostUp`, `up`, `plugin`…) sont **ignorées** et signalées : un fichier importé ne peut rien exécuter.
- `/etc/resolv.conf` n'est jamais modifié par NEXORA VPN : NetworkManager s'en charge.

## Ce qui est testé

`tests/integration/vpn.sh` crée un faux réseau complet (routeur, sites, DNS, serveurs WireGuard et OpenVPN) dans un conteneur jetable et enregistre tout ce qui sort du PC. `tests/integration/boot_vm.py` redémarre pour de vrai un NEXORA installé, blocage actif, et enregistre aussi le réseau.

Limites :

- La veille n'est testée que par une coupure et une reprise du réseau, pas sur un vrai portable.
- Aucun fournisseur du commerce n'a été essayé.
- IKEv2 n'est pas pris en charge.
- Un VPN cache ton adresse aux sites, pas ton identité : comptes, cookies et navigateur te reconnaissent toujours. Ton fournisseur VPN voit ton trafic à la place de ton opérateur.
