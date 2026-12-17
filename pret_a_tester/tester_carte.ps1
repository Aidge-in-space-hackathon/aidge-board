# Premier test sur la PYNQ-Z2 depuis Windows, par Ethernet (OpenSSH intégré à Windows).
# Prérequis : carte sur l'image LoCod (192.168.0.10, root), IP fixe 192.168.0.2/24 sur la carte réseau du PC.
# Lancer depuis ce dossier : powershell -ExecutionPolicy Bypass -File .\tester_carte.ps1
$Carte = "root@192.168.0.10"
$Opts = @("-o", "StrictHostKeyChecking=accept-new", "-o", "ConnectTimeout=5")
ssh @Opts $Carte "mkdir -p /home/root/bench"
scp @Opts encodeur_arm tuiles.bin "${Carte}:/home/root/bench/"
ssh @Opts $Carte "cd /home/root/bench && chmod +x encodeur_arm && ./encodeur_arm tuiles.bin sortie.bin 5 1"
scp @Opts "${Carte}:/home/root/bench/sortie.bin" sortie_carte.bin
Write-Host "Vérification : python ..\scripts\carte.py comparer sortie_carte.bin ref_onnxruntime.bin"
