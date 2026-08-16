import { BrowserRouter, Routes, Route } from "react-router-dom";
import StadiumMapPage from "./modules/stadium-map/StadiumMapPage";
import ZoneDetailPage from "./modules/stadium-map/components/ZoneDetailPage";
import CameraDetailPlaceholder from "./modules/stadium-map/components/CameraDetailPlaceholder";

export default function App() {
  return (
    <BrowserRouter>
      <Routes>
        <Route path="/" element={<StadiumMapPage />} />
        <Route path="/map" element={<StadiumMapPage />} />
        <Route path="/zones/:zoneId" element={<ZoneDetailPage />} />
        <Route path="/cameras/:id" element={<CameraDetailPlaceholder />} />
      </Routes>
    </BrowserRouter>
  );
}