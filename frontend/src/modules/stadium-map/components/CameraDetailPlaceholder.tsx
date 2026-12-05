import { useParams, useNavigate } from "react-router-dom";
import { cameraById } from "../data/cameraPositions";

/**
 * Placeholder for Screen 3 — Camera Detail / Live View.
 * The company-side demo of this screen is already done; in this standalone module it is a placeholder
 * that takes cameraId from the URL and shows mock info so the navigation flow can be reviewed.
 */
export default function CameraDetailPlaceholder() {
  const { id } = useParams<{ id: string }>();
  const navigate = useNavigate();
  const cam = cameraById(id ?? "");

  return (
    <div className="page-detail">
      <header className="topbar">
        <div className="topbar__left">
          <button className="back-btn" onClick={() => navigate(-1)}>
            ← Back
          </button>
          <h1 className="topbar__title">
            {cam ? `${cam.name} · ${cam.zones.join(", ")}` : "Unknown camera"}
          </h1>
        </div>
        <div className="topbar__right">
          <button className="back-btn" onClick={() => navigate(-1)}>
            Back to Map
          </button>
        </div>
      </header>

      <main className="detail-body">
        <div className="detail-stage">
          <div className="video-box">
            <video className="video-box__video" muted loop autoPlay>
              <source src="https://www.w3schools.com/html/mov_bbb.mp4" type="video/mp4" />
            </video>
            <div className="video-box__overlay">
              <span className="status-pill status-pill--live">
                <span className="status-pill__dot" /> LIVE
              </span>
            </div>
          </div>

          <div className="detail-info">
            <h2>Camera Info</h2>
            <dl className="info-grid">
              <dt>Name</dt>
              <dd>{cam?.name ?? "—"}</dd>
              <dt>Zone</dt>
              <dd>{cam ? cam.zones.join(", ") : "—"}</dd>
              <dt>Status</dt>
              <dd>
                <span style={{ color: "#22c55e" }}>●</span> Online
              </dd>
              <dt>Resolution</dt>
              <dd>1920 × 1080</dd>
            </dl>
            <p className="detail-note">
              ℹ️ This is the mock Camera Detail screen. Replace{" "}
              <code>CameraDetailPlaceholder</code> with your real Live View module
              from the company project.
            </p>
          </div>
        </div>
      </main>
    </div>
  );
}