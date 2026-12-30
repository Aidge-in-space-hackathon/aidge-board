# Chaîne de génération et de compilation croisée, identique sous Windows, Linux et en CI.
# Contient Aidge (export C++), le compilateur croisé pour la carte et qemu, qui exécute les programmes ARM sur le PC.
# docker build -t aidge-board .
# docker run --rm -v "${PWD}:/w" -w /w aidge-board sh scripts/pipeline.sh models/encodeur.onnx essai
FROM ubuntu:24.04
# g++ : version PC ; g++-arm-linux-gnueabihf : version carte ; qemu-user-static : essais de la version carte sans carte
RUN apt-get update && apt-get install -y --no-install-recommends \
      python3 python3-pip g++ g++-arm-linux-gnueabihf qemu-user-static \
    && rm -rf /var/lib/apt/lists/*
# Versions d'Aidge figées dans requirements.txt ; pytest sert aux tests du dépôt
COPY requirements.txt /tmp/
RUN pip install --break-system-packages --no-cache-dir -r /tmp/requirements.txt pytest
