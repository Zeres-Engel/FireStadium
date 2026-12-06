import type { ReactNode } from "react";
import { NavLink, useNavigate } from "react-router-dom";
import { Activity, ChevronLeft, LayoutGrid, Map as MapIcon } from "lucide-react";
import BronzeLogo from "./BronzeLogo";

interface Props {
  title: string;
  /** Show a Back button (history back; falls back to the home page when there is no history, e.g. a pasted link). */
  back?: boolean;
  /** Right-hand side content (status pills, clock, ...). */
  children?: ReactNode;
}

/**
 * Header shared by all pages. The logo goes home (the bronze-drum map) and the two tabs are the entry points of the app:
 * "Stadium Map" (the drum) and "All Cameras" (every camera with footage).
 */
export default function TopBar({ title, back = false, children }: Props) {
  const navigate = useNavigate();
  const goBack = () => (window.history.length > 1 ? navigate(-1) : navigate("/"));
  const tab = ({ isActive }: { isActive: boolean }) => `topnav__tab ${isActive ? "topnav__tab--active" : ""}`;

  return (
    <header className="topbar">
      <div className="topbar__left">
        {back && (
          <button className="back-btn" onClick={goBack}>
            <ChevronLeft size={16} /> Back
          </button>
        )}
        <NavLink to="/" className="brand brand--link" title="Trống Đồng Stadium — home">
          <BronzeLogo size={36} />
          <span className="brand__name">TRỐNG ĐỒNG STADIUM</span>
        </NavLink>
        <span className="topbar__divider" />
        <h1 className="topbar__title">{title}</h1>
      </div>

      <nav className="topnav">
        <NavLink to="/" end className={tab}>
          <MapIcon size={15} /> Stadium Map
        </NavLink>
        <NavLink to="/zones/all" className={tab}>
          <LayoutGrid size={15} /> All Cameras
        </NavLink>
        <NavLink to="/kafka" className={tab}>
          <Activity size={15} /> Kafka
        </NavLink>
      </nav>

      <div className="topbar__right">{children}</div>
    </header>
  );
}
