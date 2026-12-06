/** Polls /api/kafka (what the API consumed/produced) and /api/status; shared by every component that shows Kafka numbers. */
import { useEffect, useState } from "react";

export interface KafkaEvent {
  ts: number;
  direction: "consume" | "produce";
  topic: string;
  partition: number;
  offset: number;
  key: string;
  bytes: number;
  summary: string;
}
export interface KafkaTopic {
  name: string;
  count: number;
  lastPartition: number;
  lastOffset: number;
  lastTs: number;
}
export interface KafkaSnap {
  brokers: string;
  topics: KafkaTopic[];
  events: KafkaEvent[];
}
export interface ApiStatus {
  alerts_received: number;
  alerts_suppressed: number;
  workers: number;
  cameras_total: number;
  cameras_assigned: number;
}

export function useKafka(intervalMs = 1000, limit = 40): { kafka: KafkaSnap | null; status: ApiStatus | null; ok: boolean } {
  const [kafka, setKafka] = useState<KafkaSnap | null>(null);
  const [status, setStatus] = useState<ApiStatus | null>(null);
  const [ok, setOk] = useState(true);
  useEffect(() => {
    let off = false;
    const poll = async () => {
      try {
        const [k, s] = await Promise.all([fetch(`/api/kafka?limit=${limit}`), fetch("/api/status")]);
        if (off) return;
        setKafka((await k.json()) as KafkaSnap);
        setStatus((await s.json()) as ApiStatus);
        setOk(true);
      } catch {
        if (!off) setOk(false);
      }
    };
    void poll();
    const t = window.setInterval(poll, intervalMs);
    return () => {
      off = true;
      window.clearInterval(t);
    };
  }, [intervalMs, limit]);
  return { kafka, status, ok };
}
