# syntax=docker/dockerfile:1.7
#
# Model download tool (one-shot job): reads models.lock, downloads artifacts, checks sha256, generates labels.txt.
# Pure POSIX shell — no Python, no PyTorch.
#
#   Build context : ./backend/docker/model-fetch
#   docker build -t bronze-drum-stadium-model-fetch ./backend/docker/model-fetch
#   docker run --rm -v ./models:/models bronze-drum-stadium-model-fetch
#   FETCH_PRETRAINED=1 : also download the original PyTorch weights for fine-tuning
ARG ALPINE_VERSION=3.20
FROM alpine:${ALPINE_VERSION}

RUN apk add --no-cache curl jq ca-certificates

LABEL org.opencontainers.image.title="fs-model-fetch" \
      org.opencontainers.image.description="Download models per models.lock, verify sha256"

COPY --chmod=0755 fetch-model.sh /usr/local/bin/fetch-model.sh
COPY models.lock /etc/models.lock

# Check syntax at build time + strip CRLF (files edited on Windows).
RUN sed -i 's/\r$//' /usr/local/bin/fetch-model.sh /etc/models.lock \
 && sh -n /usr/local/bin/fetch-model.sh

# Same uid as the core (fscore 10001) so that the core can write the generated files (engine cache).
USER 10001:10001
ENV MODELS_DIR=/models MODEL=dfine_n_coco FETCH_PRETRAINED=0
ENTRYPOINT ["/usr/local/bin/fetch-model.sh"]
