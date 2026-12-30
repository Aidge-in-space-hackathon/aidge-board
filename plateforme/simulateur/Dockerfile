# Carte simulée : un serveur SSH et qemu en mode utilisateur, qui émule le Cortex-A9 de la PYNQ-Z2.
# Aucune clé dans l'image : elles sont créées au démarrage (entree.sh).
FROM ubuntu:24.04
# Les clés d'hôte créées par l'installation sont supprimées : elles seraient communes à tous
RUN apt-get update && apt-get install -y --no-install-recommends openssh-server qemu-user-static \
    && rm -rf /var/lib/apt/lists/* && rm -f /etc/ssh/ssh_host_*
COPY plateforme/simulateur/entree.sh /entree.sh
CMD ["sh", "/entree.sh"]
