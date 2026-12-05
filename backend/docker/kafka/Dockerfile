# syntax=docker/dockerfile:1.7
#
# One-shot job: create/converge the system's Kafka topics (see create-topics.sh).
# The script is packaged into the image instead of being inlined in docker-compose so that:
#   - the script is versioned together with the source and can be read/edited like regular code,
#   - the same image works for both compose and a Kubernetes Job.
#
#   Build context : ./backend/docker/kafka
#   docker build -t bronze-drum-stadium-kafka-init ./backend/docker/kafka
#
# Must match the broker version in docker-compose.yml (client tools with the same major/minor as the broker).
ARG KAFKA_VERSION=3.9.0
FROM apache/kafka:${KAFKA_VERSION}

LABEL org.opencontainers.image.title="fs-kafka-init" \
      org.opencontainers.image.description="Create/converge Kafka topics: fs.detections, fs.heartbeats, fs.assignments, DLQ"

COPY --chmod=0755 create-topics.sh /usr/local/bin/create-topics.sh

# Check syntax right at build time; also catches CRLF errors (script edited on Windows).
USER root
RUN sed -i 's/\r$//' /usr/local/bin/create-topics.sh \
 && bash -n /usr/local/bin/create-topics.sh
USER appuser

ENV BOOTSTRAP=kafka:9092 \
    REPLICATION=1 \
    MIN_ISR=1

ENTRYPOINT ["/usr/local/bin/create-topics.sh"]
