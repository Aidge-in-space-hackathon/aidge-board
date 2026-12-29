# Interface de test

Une page web pour envoyer un encodeur ARM exporté par Aidge, choisir un jeu d'images (PNG, JPG ou zip) et mesurer sa vitesse, sa mémoire et sa justesse.

```sh
docker compose up --build        # à la racine du dépôt, puis http://localhost:7870
```

![Interface](../docs/interface.png)

- **Carte simulée** : fonctionne sans carte ni clé. Un conteneur (SSH et qemu, 2 CPU, 512 Mo) reçoit les essais par le même chemin que la vraie carte. La justesse est exploitable, les temps ne le sont pas, et il n'y a pas de FPGA.
- **Carte réelle** : connexion par clé SSH, lue dans `build/cle_carte` (hors de Git, sans passphrase, clé publique inscrite sur la carte). Adresse par défaut `root@192.168.0.13`, modifiable dans la page ou par la variable `AIDGE_CARTE_HOTE`.
- **Justesse** : choisir l'ONNX du même modèle que le binaire, sinon le pourcentage n'a pas de sens.
- Les essais s'ajoutent à `resultats/mesures.csv`, partagé avec `scripts/carte.py`.

Sans Docker, pour la carte réelle seulement : `pip install -r plateforme/requirements.txt`, puis `python -m plateforme.app`.

## Accès à distance

Le plus sûr est un VPN vers le réseau local. À défaut, un lien public temporaire (gradio.live, une semaine au plus), avec connexion obligatoire. Créer un fichier `.env` à la racine, ignoré par Git :

```
AIDGE_BOARD_LIEN=1
AIDGE_BOARD_ACCES=identifiant:motdepasse
```

Le mot de passe fait 12 caractères au moins. Après `docker compose up --build -d`, l'adresse s'écrit dans `resultats/lien_distant.txt`. L'envoi de binaire est alors fermé, sauf avec `AIDGE_BOARD_LIEN_BINAIRE=1`, car un binaire s'exécute en root sur la carte. Couper le lien : `docker compose down`.
