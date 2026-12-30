# Inférence de l'encodeur ft98 (flottant, tuiles 3x64x64) sur la PYNQ-Z2, depuis Windows.
# powershell -ExecutionPolicy Bypass -File .\pret_a_tester\flottant_ft98\tester_carte.ps1 [-Carte root@192.168.0.13] [-Cle build\cle_carte]
# Sans clé SSH, le mot de passe de la carte est demandé à chaque étape (4 fois).
# Carte : adresse ; Cle : clé SSH ; Iterations : passages mesurés sur chaque tuile
param([string]$Carte = "root@192.168.0.13", [string]$Cle = "", [int]$Iterations = 5)
# Options communes à ssh et scp : la clé d'hôte de la carte est retenue à la première connexion
$Opts = @("-o", "StrictHostKeyChecking=accept-new", "-o", "ConnectTimeout=5")
if ($Cle) { $Opts += @("-i", (Resolve-Path $Cle).Path) }
# Les fichiers à envoyer sont à côté de ce script ; sur la carte, tout va dans /tmp, en mémoire vive
Set-Location $PSScriptRoot
$Dossier = "/tmp/ft98"
# Arrête le script si la dernière commande a échoué
function Verifier($etape) { if ($LASTEXITCODE -ne 0) { Write-Host "Echec : $etape"; exit 1 } }
# Envoi, inférence (mesures affichées et gardées dans mesures.txt), puis retour des latents
ssh @Opts $Carte "mkdir -p $Dossier"; Verifier "connexion"
scp @Opts encodeur_arm tuiles.bin inference.sh "${Carte}:$Dossier/"; Verifier "envoi"
ssh @Opts $Carte "sh $Dossier/inference.sh $Iterations 1" | Tee-Object -FilePath mesures.txt; Verifier "inference"
scp @Opts "${Carte}:$Dossier/sortie.bin" sortie_carte.bin; Verifier "retour des latents"
Write-Host "Justesse (Python + numpy) : python ..\..\scripts\carte.py comparer sortie_carte.bin ref_onnxruntime.bin"
