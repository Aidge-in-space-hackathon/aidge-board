#!/bin/sh
# Démarrage de la carte simulée. CLES (volume partagé avec l'interface) reçoit la clé de connexion et la clé
# d'hôte publique ; la clé d'hôte privée reste dans PRIVE.
set -eu
CLES=${CLES:-/cles-simulation}; PRIVE=${PRIVE:-/etc/aidge-board}; PORT=${PORT:-22}; umask 077
mkdir -p "$CLES" "$PRIVE"
[ "$(id -u)" != 0 ] || mkdir -p -m 755 /run/sshd
[ -f "$PRIVE/hote" ] || ssh-keygen -q -t ed25519 -N "" -C carte-simulee -f "$PRIVE/hote"
[ -f "$CLES/cle" ] || ssh-keygen -q -t ed25519 -N "" -C aidge-board-simulation -f "$CLES/cle"
echo "carte-simulee $(cut -d' ' -f1,2 "$PRIVE/hote.pub")" > "$CLES/known_hosts"
cp "$CLES/cle.pub" "$PRIVE/authorized_keys"
cat > "$PRIVE/sshd_config" <<FIN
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
exec /usr/sbin/sshd -D -e -f "$PRIVE/sshd_config"
