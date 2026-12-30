#!/bin/sh
# Démarrage de la carte simulée. CLES (volume partagé avec l'interface) reçoit la clé de connexion et la clé
# d'hôte publique ; la clé d'hôte privée reste dans PRIVE.
set -eu  # arrêt à la première erreur ou variable absente
CLES=${CLES:-/cles-simulation}
PRIVE=${PRIVE:-/etc/aidge-board}
PORT=${PORT:-22}
umask 077  # fichiers créés lisibles par leur seul propriétaire
mkdir -p "$CLES" "$PRIVE"
[ "$(id -u)" != 0 ] || mkdir -p -m 755 /run/sshd  # dossier exigé par sshd, créé seulement en root
# Clés créées au premier démarrage, puis gardées.
[ -f "$PRIVE/hote" ] || ssh-keygen -q -t ed25519 -N "" -C carte-simulee -f "$PRIVE/hote"
[ -f "$CLES/cle" ] || ssh-keygen -q -t ed25519 -N "" -C aidge-board-simulation -f "$CLES/cle"
# L'interface vérifie ainsi qu'elle parle bien à cette machine.
echo "carte-simulee $(cut -d' ' -f1,2 "$PRIVE/hote.pub")" >"$CLES/known_hosts"
cp "$CLES/cle.pub" "$PRIVE/authorized_keys"
# Serveur minimal : connexion par clé uniquement, aucune redirection. QEMU_CPU impose le processeur de la carte.
cat >"$PRIVE/sshd_config" <<FIN
Port $PORT
HostKey $PRIVE/hote
AuthorizedKeysFile $PRIVE/authorized_keys
PidFile none
PermitRootLogin prohibit-password
PasswordAuthentication no
KbdInteractiveAuthentication no
AllowTcpForwarding no
AllowAgentForwarding no
X11Forwarding no
SetEnv QEMU_CPU=cortex-a9
Subsystem sftp internal-sftp
FIN
exec /usr/sbin/sshd -D -e -f "$PRIVE/sshd_config"  # remplace ce script : le conteneur s'arrête avec le serveur
