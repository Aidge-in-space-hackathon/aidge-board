# Interface Gradio d'Aidge-board (voir docker-compose.yml). Sans rapport avec le Dockerfile de compilation, à la racine.
FROM python:3.12-slim
RUN apt-get update && apt-get install -y --no-install-recommends openssh-client \
    && rm -rf /var/lib/apt/lists/*
COPY plateforme/requirements.txt /tmp/requirements.txt
RUN pip install --no-cache-dir -r /tmp/requirements.txt
WORKDIR /depot
COPY plateforme ./plateforme
ENV PYTHONUNBUFFERED=1 GRADIO_ANALYTICS_ENABLED=False
CMD ["python", "-m", "plateforme.app"]
