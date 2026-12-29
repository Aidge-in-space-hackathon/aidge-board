# Chaîne de génération et de compilation croisée, identique sous Windows, Linux et en CI.
# docker build -t aidge-board .
# docker run --rm -v "${PWD}:/w" -w /w aidge-board sh scripts/pipeline.sh models/encodeur.onnx essai
FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends \
      python3 python3-pip g++ g++-arm-linux-gnueabihf qemu-user-static \
    && rm -rf /var/lib/apt/lists/*
COPY requirements.txt /tmp/
RUN pip install --break-system-packages --no-cache-dir -r /tmp/requirements.txt pytest
