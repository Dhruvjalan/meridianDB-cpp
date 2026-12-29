import { useEffect, useMemo, useState } from "react";
import type { FormEvent } from "react";

type Point = {
  id: string;
  latitude: number;
  longitude: number;
};

type Health = {
  status: string;
  node_count: number;
  max_response_points: number;
};

type QueryResponse = {
  returned_count: number;
  matched_count: number;
  truncated: boolean;
  points: Point[];
};

type QueryMode = "bbox" | "radius" | "knn";

const initialForm = {
  min_lat: "12.90",
  min_lon: "77.50",
  max_lat: "13.05",
  max_lon: "77.70",
  lat: "12.9716",
  lon: "77.5946",
  radius_m: "1000",
  k: "25",
};

async function requestJson<T>(url: string): Promise<T> {
  const response = await fetch(url);
  const payload: unknown = await response.json();
  if (!response.ok) {
    const message =
      typeof payload === "object" &&
      payload !== null &&
      "error" in payload &&
      typeof payload.error === "string"
        ? payload.error
        : `Request failed (${response.status})`;
    throw new Error(message);
  }
  return payload as T;
}

function formatNumber(value: number, digits = 5): string {
  return new Intl.NumberFormat(undefined, { maximumFractionDigits: digits }).format(value);
}

function App() {
  const [health, setHealth] = useState<Health | null>(null);
  const [healthError, setHealthError] = useState("");
  const [mode, setMode] = useState<QueryMode>("bbox");
  const [form, setForm] = useState(initialForm);
  const [result, setResult] = useState<QueryResponse | null>(null);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState("");

  useEffect(() => {
    let active = true;
    const loadHealth = async () => {
      try {
        const status = await requestJson<Health>("/api/health");
        if (active) {
          setHealth(status);
          setHealthError("");
        }
      } catch (reason) {
        if (active) {
          setHealth(null);
          setHealthError(reason instanceof Error ? reason.message : "Could not reach API");
        }
      }
    };
    void loadHealth();
    const interval = window.setInterval(loadHealth, 10000);
    return () => {
      active = false;
      window.clearInterval(interval);
    };
  }, []);

  const queryUrl = useMemo(() => {
    const params = new URLSearchParams();
    if (mode === "bbox") {
      params.set("min_lat", form.min_lat);
      params.set("min_lon", form.min_lon);
      params.set("max_lat", form.max_lat);
      params.set("max_lon", form.max_lon);
    } else {
      params.set("lat", form.lat);
      params.set("lon", form.lon);
      if (mode === "radius") {
        params.set("radius_m", form.radius_m);
      } else {
        params.set("k", form.k);
      }
    }
    return `/api/query/${mode}?${params.toString()}`;
  }, [form, mode]);

  async function submitQuery(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setLoading(true);
    setError("");
    try {
      const response = await requestJson<QueryResponse>(queryUrl);
      setResult(response);
    } catch (reason) {
      setResult(null);
      setError(reason instanceof Error ? reason.message : "Query failed");
    } finally {
      setLoading(false);
    }
  }

  function updateField(field: keyof typeof initialForm, value: string) {
    setForm((current) => ({ ...current, [field]: value }));
  }

  const plot = useMemo(() => {
    if (!result || result.points.length === 0) {
      return [];
    }
    const latitudes = result.points.map((point) => point.latitude);
    const longitudes = result.points.map((point) => point.longitude);
    const minLat = Math.min(...latitudes);
    const maxLat = Math.max(...latitudes);
    const minLon = Math.min(...longitudes);
    const maxLon = Math.max(...longitudes);
    const latSpan = Math.max(maxLat - minLat, 1e-8);
    const lonSpan = Math.max(maxLon - minLon, 1e-8);
    return result.points.map((point) => ({
      ...point,
      x: 8 + ((point.longitude - minLon) / lonSpan) * 84,
      y: 92 - ((point.latitude - minLat) / latSpan) * 84,
    }));
  }, [result]);

  return (
    <main className="shell">
      <header className="topbar">
        <a className="brand" href="/" aria-label="Meridian home">
          <span className="brand-mark">M</span>
          <span>MERIDIAN<span className="brand-dot">.</span></span>
        </a>
        <div className="top-meta">
          <span className={`status-dot ${health ? "online" : "offline"}`} />
          <span>{health ? "ENGINE CONNECTED" : "ENGINE OFFLINE"}</span>
          <span className="divider">/</span>
          <span>LOCAL SPATIAL DB</span>
        </div>
      </header>

      <section className="intro">
        <div>
          <p className="eyebrow">SPATIAL DATA EXPLORER <span>—</span> 01</p>
          <h1>Find your<br /><em>coordinates.</em></h1>
          <p className="lede">
            Query the loaded OpenStreetMap node set with the Meridian C++ spatial engine.
          </p>
        </div>
        <div className="health-card">
          <div className="card-kicker">ACTIVE DATASET</div>
          <div className="dataset-value">{health ? formatNumber(health.node_count, 0) : "—"}</div>
          <div className="dataset-label">nodes available</div>
          <div className="health-rule" />
          <div className="dataset-foot">
            <span className={health ? "text-online" : "text-muted"}>
              {health ? "READY FOR QUERY" : healthError || "WAITING FOR API"}
            </span>
            <span>HTTP · 127.0.0.1</span>
          </div>
        </div>
      </section>

      <section className="workspace">
        <aside className="query-panel">
          <div className="panel-heading">
            <div>
              <span className="section-index">01 / QUERY</span>
              <h2>Spatial search</h2>
            </div>
            <span className="tiny-symbol">⌖</span>
          </div>

          <div className="mode-tabs" role="tablist" aria-label="Query type">
            {([
              ["bbox", "Bounds"],
              ["radius", "Radius"],
              ["knn", "Nearest"],
            ] as const).map(([key, label]) => (
              <button
                className={mode === key ? "mode-tab active" : "mode-tab"}
                key={key}
                onClick={() => setMode(key)}
                role="tab"
                aria-selected={mode === key}
                type="button"
              >
                {label}
              </button>
            ))}
          </div>

          <form onSubmit={submitQuery}>
            {mode === "bbox" ? (
              <div className="form-grid">
                <NumberField label="MIN LATITUDE" value={form.min_lat} onChange={(v) => updateField("min_lat", v)} />
                <NumberField label="MIN LONGITUDE" value={form.min_lon} onChange={(v) => updateField("min_lon", v)} />
                <NumberField label="MAX LATITUDE" value={form.max_lat} onChange={(v) => updateField("max_lat", v)} />
                <NumberField label="MAX LONGITUDE" value={form.max_lon} onChange={(v) => updateField("max_lon", v)} />
              </div>
            ) : (
              <div className="form-grid">
                <NumberField label="LATITUDE" value={form.lat} onChange={(v) => updateField("lat", v)} />
                <NumberField label="LONGITUDE" value={form.lon} onChange={(v) => updateField("lon", v)} />
                {mode === "radius" ? (
                  <NumberField label="RADIUS · METRES" value={form.radius_m} onChange={(v) => updateField("radius_m", v)} />
                ) : (
                  <NumberField label="RESULT COUNT · K" value={form.k} onChange={(v) => updateField("k", v)} />
                )}
              </div>
            )}
            <button className="submit-button" type="submit" disabled={loading || !health}>
              <span>{loading ? "RUNNING QUERY" : "RUN SPATIAL QUERY"}</span>
              <span className="button-arrow">↗</span>
            </button>
          </form>

          <div className="query-note">
            <span className="note-line" />
            <p>
              {mode === "bbox" && "Inclusive latitude / longitude bounds"}
              {mode === "radius" && "Exact Haversine distance · metres"}
              {mode === "knn" && "Sorted by distance, then OSM node ID"}
            </p>
          </div>
          {error && <div className="error-box" role="alert">{error}</div>}
          {!health && (
            <div className="offline-hint">
              Start the C++ API and keep it running. See <code>RUN.md</code> for the steps.
            </div>
          )}
        </aside>

        <section className="results-panel">
          <div className="results-heading">
            <div>
              <span className="section-index">02 / RESULTS</span>
              <h2>{result ? "Query output" : "Awaiting query"}</h2>
            </div>
            {result && (
              <div className="result-count">
                <strong>{formatNumber(result.matched_count, 0)}</strong>
                <span>matched</span>
              </div>
            )}
          </div>

          <div className="map-frame">
            <div className="map-topline">
              <span><i className="legend-dot" /> OSM NODE</span>
              <span>LAT / LON DISTRIBUTION</span>
            </div>
            <div className="map-grid">
              {result && plot.length > 0 ? (
                <svg className="scatter" viewBox="0 0 100 100" role="img" aria-label="Queried points plotted by latitude and longitude">
                  {plot.map((point) => (
                    <circle
                      key={point.id}
                      cx={point.x}
                      cy={point.y}
                      r={plot.length > 500 ? 0.45 : 0.8}
                      className="point-mark"
                    >
                      <title>Node {point.id}: {point.latitude}, {point.longitude}</title>
                    </circle>
                  ))}
                </svg>
              ) : (
                <div className="map-empty">
                  <span className="crosshair">＋</span>
                  <span>{result ? "NO NODES IN THIS QUERY" : "RUN A QUERY TO PLOT NODES"}</span>
                </div>
              )}
              <div className="map-coordinate coordinate-top">N ↑</div>
              <div className="map-coordinate coordinate-bottom">W ← &nbsp;·&nbsp; LONGITUDE &nbsp;·&nbsp; → E</div>
            </div>
            <div className="map-foot">
              <span>{result ? `${formatNumber(result.returned_count, 0)} POINTS PLOTTED` : "PLOT PREVIEW"}</span>
              <span>SCHEMATIC · NOT A BASEMAP</span>
            </div>
          </div>

          <div className="table-heading">
            <span>NODE RECORDS</span>
            {result?.truncated && <span className="truncated">DISPLAY LIMITED TO 5,000</span>}
          </div>
          <div className="table-wrap">
            <table>
              <thead>
                <tr><th>OSM NODE ID</th><th>LATITUDE</th><th>LONGITUDE</th><th>COORDINATE</th></tr>
              </thead>
              <tbody>
                {result?.points.slice(0, 8).map((point) => (
                  <tr key={point.id}>
                    <td className="id-cell">{point.id}</td>
                    <td>{point.latitude.toFixed(6)}</td>
                    <td>{point.longitude.toFixed(6)}</td>
                    <td className="coordinate-cell">{point.latitude.toFixed(4)}° / {point.longitude.toFixed(4)}°</td>
                  </tr>
                ))}
                {!result && <tr><td className="empty-row" colSpan={4}>No query has been run yet.</td></tr>}
                {result?.points.length === 0 && <tr><td className="empty-row" colSpan={4}>No nodes matched these parameters.</td></tr>}
              </tbody>
            </table>
          </div>
          {result && result.points.length > 8 && (
            <p className="table-caption">Showing first 8 records. API response contains {formatNumber(result.returned_count, 0)}.</p>
          )}
        </section>
      </section>

      <footer>
        <span>MERIDIAN <b>0.1</b></span>
        <span>ENGINE QUERIES EXECUTED IN C++20</span>
        <span>NO ROUTING / VRP DATA IN THIS RELEASE</span>
      </footer>
    </main>
  );
}

function NumberField({
  label,
  value,
  onChange,
}: {
  label: string;
  value: string;
  onChange: (value: string) => void;
}) {
  return (
    <label className="field">
      <span>{label}</span>
      <input
        inputMode="decimal"
        value={value}
        onChange={(event) => onChange(event.target.value)}
        required
      />
    </label>
  );
}

export default App;
