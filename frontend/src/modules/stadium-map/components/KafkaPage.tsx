import type { ReactNode } from "react";
import { ArrowRight, Database, HardDrive, Monitor, Radio, Server } from "lucide-react";
import TopBar from "./TopBar";
import { EvidenceThumb, useEvidence } from "./EvidenceModal";
import { alertMeta } from "../alertMeta";
import { cameraById } from "../data/cameraPositions";
import { useAlerts } from "../store/alertStore";
import { useKafka } from "../store/kafkaStore";

const ago = (ts: number) => {
  const s = Math.max(0, Math.round((Date.now() - ts) / 1000));
  return s < 60 ? `${s}s ago` : `${Math.floor(s / 60)}m ${s % 60}s ago`;
};
const clock = (ts: number) => new Date(ts).toLocaleTimeString([], { hour12: false });

function Node({ icon, title, lines, accent = false }: { icon: ReactNode; title: string; lines: string[]; accent?: boolean }) {
  return (
    <div className={`kf-node ${accent ? "kf-node--accent" : ""}`}>
      <div className="kf-node__icon">{icon}</div>
      <strong>{title}</strong>
      {lines.map((l, i) => (
        <span key={i}>{l}</span>
      ))}
    </div>
  );
}

/**
 * The event flow made visible: core engine -> Kafka -> API -> dashboard, with the evidence stored in MinIO.
 * Every number comes from the API (what it really consumed and produced), not from the browser.
 */
export default function KafkaPage() {
  const { kafka, status, ok } = useKafka(1000, 60);
  const { all } = useAlerts();
  const { open, modal } = useEvidence();
  const withEvidence = all.filter((a) => a.evidenceUrl);
  const det = kafka?.topics.find((t) => t.name === "fs.detections");
  const hb = kafka?.topics.find((t) => t.name === "fs.heartbeats");

  return (
    <div className="page-detail">
      <TopBar back title="Kafka event flow">
        <div className={`status-pill ${ok ? "status-pill--live" : ""}`}>
          <span className="status-pill__dot" />
          {ok ? "API connected" : "API unreachable"}
        </div>
      </TopBar>
      <main className="kf-body">
        <section className="kf-flow">
          <Node
            icon={<Server size={20} />}
            title="Core engine"
            lines={[
              status ? `${status.workers} worker · ${status.cameras_assigned}/${status.cameras_total} cameras` : "…",
              hb ? `heartbeats: ${hb.count}` : "…",
              "simulated: replays recorded detections",
            ]}
          />
          <ArrowRight className="kf-arrow" />
          <Node
            icon={<Radio size={20} />}
            title="Kafka · fs.detections"
            accent
            lines={[
              det ? `${det.count} messages seen` : "…",
              det ? `last: partition ${det.lastPartition} · offset ${det.lastOffset}` : "…",
              `brokers: ${kafka?.brokers ?? "…"}`,
            ]}
          />
          <ArrowRight className="kf-arrow" />
          <Node
            icon={<Database size={20} />}
            title="fs_api (C++)"
            lines={[
              status ? `${status.alerts_received} alerts received` : "…",
              status ? `${status.alerts_suppressed} suppressed (cooldown)` : "…",
              "scheduler · dedup · SSE",
            ]}
          />
          <ArrowRight className="kf-arrow" />
          <Node icon={<Monitor size={20} />} title="Dashboard" lines={["live over SSE", `${all.length} alerts this session`, "tiles · map · evidence viewer"]} />
          <div className="kf-minio">
            <Node
              icon={<HardDrive size={20} />}
              title="MinIO · bucket “evidence”"
              lines={[`${withEvidence.length} snapshots referenced`, "object key travels in the Kafka message", "private, read through the API"]}
            />
          </div>
        </section>

        <section className="kf-grid">
          <div className="cd-card">
            <h3>Topics (as seen by the API)</h3>
            <table className="kf-table">
              <thead>
                <tr>
                  <th>Topic</th>
                  <th>Messages</th>
                  <th>Last partition</th>
                  <th>Last offset</th>
                  <th>Last seen</th>
                </tr>
              </thead>
              <tbody>
                {(kafka?.topics ?? []).map((t) => (
                  <tr key={t.name}>
                    <td>
                      <code>{t.name}</code>
                    </td>
                    <td>{t.count}</td>
                    <td>{t.lastPartition}</td>
                    <td>{t.lastOffset >= 0 ? t.lastOffset : "—"}</td>
                    <td>{ago(t.lastTs)}</td>
                  </tr>
                ))}
              </tbody>
            </table>
            <p className="cd-muted" style={{ marginTop: 10 }}>
              fs.detections is keyed by camera id (12 partitions), so the alerts of one camera stay in order. fs.heartbeats is worker liveness.
              fs.assignments (out) is the scheduler telling a worker which cameras it owns.
            </p>
          </div>

          <div className="cd-card">
            <h3>
              Live event log <span className="cd-count">{kafka?.events.length ?? 0}</span>
            </h3>
            <div className="kf-log">
              {(kafka?.events ?? []).map((e, i) => (
                <div key={`${e.ts}-${i}`} className={`kf-log__row kf-log__row--${e.direction}`}>
                  <span className="kf-log__t">{clock(e.ts)}</span>
                  <span className="kf-log__dir">{e.direction === "consume" ? "◀ in" : "▶ out"}</span>
                  <code>{e.topic}</code>
                  <span className="cd-muted">{e.offset >= 0 ? `p${e.partition} @${e.offset}` : `p${e.partition}`}</span>
                  <span className="kf-log__key">{e.key}</span>
                  <span className="kf-log__sum">{e.summary}</span>
                </div>
              ))}
            </div>
          </div>
        </section>

        <section className="cd-card">
          <h3>
            Evidence stored in MinIO <span className="cd-count">{withEvidence.length}</span>
          </h3>
          {withEvidence.length === 0 ? (
            <p className="cd-muted">No alert with evidence yet.</p>
          ) : (
            <div className="kf-gallery">
              {withEvidence.slice(0, 18).map((a) => (
                <button key={a.id} className="kf-gallery__item" onClick={() => open(a)}>
                  <EvidenceThumb alert={a} />
                  <span className="kf-gallery__cap">
                    <strong>
                      {alertMeta(a.type).emoji} {alertMeta(a.type).label} {Math.round(a.confidence * 100)}%
                    </strong>
                    <span>
                      {cameraById(a.cameraId)?.name ?? a.cameraId} · {clock(Date.parse(a.detectedAt))}
                    </span>
                    {a.kafka && (
                      <span className="cd-muted">
                        p{a.kafka.partition} @{a.kafka.offset}
                      </span>
                    )}
                    <code className="kf-gallery__key">{a.evidenceKey}</code>
                  </span>
                </button>
              ))}
            </div>
          )}
        </section>
      </main>
      {modal}
    </div>
  );
}
