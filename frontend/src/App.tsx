import { BrowserRouter, Routes, Route } from "react-router-dom";
import StadiumMapPage from "./modules/stadium-map/StadiumMapPage";
import ZoneDetailPage from "./modules/stadium-map/components/ZoneDetailPage";
import CameraDetailPage from "./modules/stadium-map/components/CameraDetailPage";
import KafkaPage from "./modules/stadium-map/components/KafkaPage";

export default function App() {
  return (
    <BrowserRouter>
      <Routes>
        <Route path="/" element={<StadiumMapPage />} />
        <Route path="/map" element={<StadiumMapPage />} />
        <Route path="/zones/:zoneId" element={<ZoneDetailPage />} />
        <Route path="/cameras/:id" element={<CameraDetailPage />} />
        <Route path="/kafka" element={<KafkaPage />} />
      </Routes>
    </BrowserRouter>
  );
}