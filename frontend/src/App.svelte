<script lang="ts">
  import { onMount } from "svelte";
  import {
    Activity,
    CloudRain,
    Droplets,
    RefreshCw,
    Thermometer,
    Wind,
  } from "@lucide/svelte";
  import WeatherChart from "./lib/WeatherChart.svelte";
  import {
    fetchDashboardData,
    type RangePreset,
    type WeatherReading,
  } from "./lib/api";

  const ranges: { value: RangePreset; label: string }[] = [
    { value: "24h", label: "24 hours" },
    { value: "7d", label: "7 days" },
    { value: "30d", label: "30 days" },
    { value: "all", label: "All time" },
  ];
  let selectedRange: RangePreset = "24h";
  let readings: WeatherReading[] = [];
  let summary: WeatherReading[] = [];
  let latest: WeatherReading | null = null;
  let healthState = "UNKNOWN";
  let loading = true;
  let refreshing = false;
  let errorMessage = "";
  let lastUpdatedAt: Date | null = null;
  let showTemperature = true;
  let showHumidity = true;
  let showWind = false;
  let showRain = true;
  let activeController: AbortController | null = null;
  let intervalId: ReturnType<typeof setInterval> | null = null;

  function formatTimestamp(value: string): string {
    return new Intl.DateTimeFormat(undefined, {
      dateStyle: "medium",
      timeStyle: "short",
    }).format(new Date(value));
  }
  function formatNumber(
    value: number | null | undefined,
    suffix: string,
  ): string {
    return value == null ? "—" : `${value.toFixed(1)}${suffix}`;
  }
  async function loadDashboard(range = selectedRange, initial = false) {
    activeController?.abort();
    const controller = new AbortController();
    activeController = controller;
    selectedRange = range;
    if (initial) loading = true;
    else refreshing = true;
    errorMessage = "";
    try {
      const data = await fetchDashboardData(range, controller.signal);
      if (controller.signal.aborted) return;
      healthState = data.health.state;
      latest = data.latest.item;
      readings = data.history.items;
      summary = data.summary.items;
      lastUpdatedAt = new Date();
    } catch (error) {
      if (!controller.signal.aborted) {
        healthState = "UNKNOWN";
        if (initial) {
          readings = [];
          summary = [];
        }
        errorMessage =
          error instanceof Error ? error.message : "Unknown dashboard error";
      }
    } finally {
      if (activeController === controller) {
        activeController = null;
        loading = false;
        refreshing = false;
      }
    }
  }
  function visibilityChanged() {
    if (document.visibilityState === "visible") void loadDashboard();
  }
  onMount(() => {
    void loadDashboard(selectedRange, true);
    intervalId = setInterval(() => {
      if (document.visibilityState === "visible" && !activeController)
        void loadDashboard();
    }, 15_000);
    document.addEventListener("visibilitychange", visibilityChanged);
    return () => {
      activeController?.abort();
      if (intervalId) clearInterval(intervalId);
      document.removeEventListener("visibilitychange", visibilityChanged);
    };
  });
</script>

<svelte:head>
  <title>Weather station | Mortimer IoT</title>
  <meta
    name="description"
    content="Live readings and history from the Mortimer IoT weather station."
  />
</svelte:head>

<header class="topbar">
  <div class="topbar-inner">
    <div class="brand">
      <span class="brand-mark">
        <Activity size={19} strokeWidth={2.2} />
      </span><span>MORTIMER <b> / </b> WEATHER</span>
    </div>
    <div class="topbar-right">
      <span class:online={healthState === "OK"} class="connection">
        <i></i>{healthState === "OK" ? "API online" : "API unavailable"}
      </span><button
        class="icon-button"
        type="button"
        title="Refresh readings"
        aria-label="Refresh readings"
        disabled={refreshing}
        on:click={() => void loadDashboard()}
      >
        <RefreshCw size={17} class={refreshing ? "spinning" : ""} />
      </button>
    </div>
  </div>
</header>

<main class="page-shell">
  <div class="page-heading">
    <div>
      <div class="eyebrow"><span></span> LIVE MONITORING</div>
      <h1>Weather station</h1>
      <p>Current conditions and observations</p>
    </div>
    <div class="updated">
      {lastUpdatedAt
        ? `Updated ${lastUpdatedAt.toLocaleTimeString([], { hour: "2-digit", minute: "2-digit" })}`
        : "Waiting for update"}
    </div>
  </div>
  {#if errorMessage}<div class="alert" role="alert">
      <strong>Unable to update dashboard</strong><span>{errorMessage}</span>
    </div>{/if}

  <section class="overview" aria-label="Current conditions">
    <article class="metric temperature">
      <div class="metric-top">
        <span>Temperature</span><Thermometer size={19} />
      </div>
      <div class="metric-value">
        {formatNumber(latest?.temperature, "")}<small>°C</small>
      </div>
      <div class="metric-note">
        {latest ? formatTimestamp(latest.recorded_at) : "No reading yet"}
      </div>
    </article>
    <article class="metric humidity">
      <div class="metric-top"><span>Humidity</span><Droplets size={19} /></div>
      <div class="metric-value">
        {formatNumber(latest?.humidity, "")}<small>%</small>
      </div>
      <div class="metric-note">Relative humidity</div>
    </article>
    <article class="metric wind">
      <div class="metric-top"><span>Wind speed</span><Wind size={19} /></div>
      <div class="metric-value">
        {formatNumber(latest?.wind_speed, "")}<small>km/h</small>
      </div>
      <div class="metric-note">Latest observation</div>
    </article>
    <article class="metric rain">
      <div class="metric-top">
        <span>Rainfall today</span><CloudRain size={19} />
      </div>
      <div class="metric-value">
        {formatNumber(latest?.rainfall_24h_mm, "")}<small>mm</small>
      </div>
      <div class="metric-note">
        {latest?.rainfall_mm == null
          ? "Rain sensor data unavailable"
          : `${formatNumber(latest.rainfall_mm, " mm")} since station restart`}
      </div>
    </article>
  </section>

  <section class="history-section">
    <div class="section-heading">
      <div>
        <div class="eyebrow muted">OBSERVATIONS</div>
        <h2>Weather history</h2>
        <p>Explore conditions over time</p>
      </div>
      <div class="range-group" aria-label="History range">
        {#each ranges as range}<button
            type="button"
            class:selected={selectedRange === range.value}
            aria-pressed={selectedRange === range.value}
            on:click={() => void loadDashboard(range.value, true)}
          >
            {range.label}
          </button>{/each}
      </div>
    </div>
    <div class="chart-panel">
      <div class="chart-toolbar">
        <div>
          <h3>Conditions over time</h3>
          <span>Average readings · rainfall per time bucket</span>
        </div>
        <div class="chart-filters" aria-label="Chart series">
          <label class="filter temp-filter">
            <input type="checkbox" bind:checked={showTemperature} /> Temperature
          </label><label class="filter humidity-filter">
            <input type="checkbox" bind:checked={showHumidity} /> Humidity
          </label><label class="filter wind-filter">
            <input type="checkbox" bind:checked={showWind} /> Wind
          </label><label class="filter rain-filter">
            <input type="checkbox" bind:checked={showRain} /> Rainfall
          </label>
        </div>
      </div>
      {#if loading}<div class="chart-placeholder">
          Loading observations...
        </div>{:else if summary.length === 0}<div class="chart-placeholder">
          No observations in this period.
        </div>{:else}<WeatherChart
          readings={summary}
          temperature={showTemperature}
          humidity={showHumidity}
          wind={showWind}
          rain={showRain}
        />{/if}
      <div class="chart-foot">
        <span>Temperature °C · Humidity % · Wind km/h · Rainfall mm</span><span>
          {summary.length} time buckets
        </span>
      </div>
    </div>
  </section>

  <section class="recent-section">
    <div class="section-heading">
      <div>
        <div class="eyebrow muted">STATION LOG</div>
        <h2>Recent readings</h2>
      </div>
      <span class="table-count">{readings.length} latest readings</span>
    </div>
    {#if loading}<div class="table-empty">
        Loading readings...
      </div>{:else if readings.length === 0}<div class="table-empty">
        No readings in this period.
      </div>{:else}<div class="table-scroll">
        <table>
          <thead>
            <tr>
              <th>Recorded</th><th>Temperature</th><th>Humidity</th><th>
                Wind
              </th><th>Rainfall interval</th><th>Rainfall today</th>
            </tr>
          </thead><tbody>
            {#each readings as reading (reading.id)}<tr>
                <td>{formatTimestamp(reading.recorded_at)}</td><td>
                  {formatNumber(reading.temperature, " °C")}
                </td><td>{formatNumber(reading.humidity, " %")}</td><td>
                  {formatNumber(reading.wind_speed, " km/h")}
                </td><td>
                  {formatNumber(reading.rainfall_interval_mm, " mm")}
                </td><td>{formatNumber(reading.rainfall_24h_mm, " mm")}</td>
              </tr>{/each}
          </tbody>
        </table>
      </div>{/if}
  </section>
  <footer>
    <span>MORTIMER IOT <b> / </b> WEATHER STATION</span><span>
      Times shown in your local timezone
    </span>
  </footer>
</main>
