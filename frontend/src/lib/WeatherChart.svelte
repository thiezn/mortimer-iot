<script lang="ts">
  import { onMount } from "svelte";
  import Chart from "chart.js/auto";
  import type { WeatherReading } from "./api";

  export let readings: WeatherReading[] = [];
  export let temperature = true;
  export let humidity = true;
  export let wind = false;
  export let rain = true;

  let canvas: HTMLCanvasElement;
  let chart: Chart | undefined;

  function updateChart() {
    if (!chart) return;
    const points = (key: keyof WeatherReading) =>
      readings.map((reading) => ({
        x: new Date(reading.recorded_at).getTime(),
        y: reading[key] as number | null,
      }));
    chart.data.datasets = [
      {
        type: "line",
        label: "Temperature (°C)",
        data: points("temperature"),
        borderColor: "#d85c42",
        backgroundColor: "#d85c42",
        yAxisID: "temperature",
        hidden: !temperature,
        pointRadius: readings.length === 1 ? 3 : 0,
        borderWidth: 2,
        tension: 0.18,
      },
      {
        type: "line",
        label: "Humidity (%)",
        data: points("humidity"),
        borderColor: "#267d82",
        backgroundColor: "#267d82",
        yAxisID: "humidity",
        hidden: !humidity,
        pointRadius: readings.length === 1 ? 3 : 0,
        borderWidth: 2,
        tension: 0.18,
      },
      {
        type: "line",
        label: "Wind (km/h)",
        data: points("wind_speed"),
        borderColor: "#a67523",
        backgroundColor: "#a67523",
        yAxisID: "wind",
        hidden: !wind,
        pointRadius: readings.length === 1 ? 3 : 0,
        borderWidth: 2,
        tension: 0.18,
      },
      {
        type: "bar",
        label: "Rainfall (mm)",
        data: points("rainfall_interval_mm"),
        backgroundColor: "#6e9fc8aa",
        yAxisID: "rain",
        hidden: !rain,
        borderRadius: 1,
      },
    ];
    chart.options.scales!.temperature!.display = temperature;
    chart.options.scales!.humidity!.display = humidity;
    chart.options.scales!.wind!.display = wind;
    chart.options.scales!.rain!.display = rain;
    chart.update("none");
  }

  $: if (readings && chart) {
    temperature;
    humidity;
    wind;
    rain;
    updateChart();
  }

  onMount(() => {
    chart = new Chart(canvas, {
      type: "line",
      data: { datasets: [] },
      options: {
        responsive: true,
        maintainAspectRatio: false,
        parsing: false,
        normalized: true,
        interaction: { mode: "index", intersect: false },
        plugins: {
          legend: { display: false },
          tooltip: {
            callbacks: {
              title: (items) =>
                items[0]?.parsed.x != null
                  ? new Date(items[0].parsed.x).toLocaleString()
                  : "",
            },
          },
        },
        scales: {
          x: {
            type: "linear",
            grid: { display: false },
            ticks: {
              maxTicksLimit: 6,
              maxRotation: 0,
              callback: (value) =>
                new Date(Number(value)).toLocaleDateString(undefined, {
                  month: "short",
                  day: "numeric",
                  hour: "2-digit",
                  minute: "2-digit",
                }),
            },
          },
          temperature: {
            type: "linear",
            position: "left",
            grid: { color: "#e8eeeb" },
            ticks: { color: "#b44b36", maxTicksLimit: 5 },
          },
          humidity: {
            type: "linear",
            position: "right",
            min: 0,
            max: 100,
            grid: { drawOnChartArea: false },
            ticks: { color: "#267d82", maxTicksLimit: 5 },
          },
          wind: {
            type: "linear",
            position: "right",
            beginAtZero: true,
            grid: { drawOnChartArea: false },
            ticks: { color: "#a67523", maxTicksLimit: 5 },
          },
          rain: {
            type: "linear",
            position: "right",
            beginAtZero: true,
            grid: { drawOnChartArea: false },
            ticks: { color: "#527fa6", maxTicksLimit: 5 },
          },
        },
      },
    });
    updateChart();
    return () => chart?.destroy();
  });
</script>

<div class="chart-canvas">
  <canvas bind:this={canvas} aria-label="Weather history chart"></canvas>
</div>
