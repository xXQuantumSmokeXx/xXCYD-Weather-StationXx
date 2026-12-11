// Pure helpers for the /variants route: US variant share from CDC plus the WHO
// variant-under-monitoring listing. No network calls here; worker.js fetches,
// caches and serves. Proposal: MayDay-AI proposals/2026-12-11-covid-variants-lane.md

export const CDC_VARIANTS_API = "https://data.cdc.gov/resource/jr58-6ysp.json";

// Hand-entered WHO listing. Edit by hand (Commander or Six) after each WHO listing
// change and at the monthly check. The date is WHO's listing date, not ours.
export const WHO_VARIANT_LISTING = {
  as_of: "2026-11-19",
  source: "WHO SARS-CoV-2 variant tracking page",
  url: "https://www.who.int/activities/tracking-SARS-CoV-2-variants",
  items: [{ lineage: "PJ.2.1", status: "VUM", designated: "2026-11-19" }],
};

// Empirical 4-week US shares only. The smoothed (Nowcast) series stops at the
// period ending 2026-04-11, so it is excluded on purpose.
const CDC_QUERY = {
  $where: "usa_or_hhsregion='USA' AND modeltype='empiric' AND time_interval='4_week'",
  $order: "week_ending DESC",
  $limit: "1000",
};

export function cdcUrl() {
  return `${CDC_VARIANTS_API}?${new URLSearchParams(CDC_QUERY)}`;
}

const pct = (x) => Math.round(x * 10) / 10;

const fmt = (r) => ({
  variant: r.variant,
  period_end: r.week,
  share_pct: pct(r.share),
  ci_pct: [pct(r.lo), pct(r.hi)],
  created: r.created,
});

// One row per (period-end week, variant). CDC re-issues rows as revisions with a
// later creation_date; the latest creation_date wins. Rows with no usable share
// are dropped, so a "NULL" count cannot become a number.
export function dedupeRows(rows) {
  const best = new Map();
  for (const r of rows || []) {
    const week = String(r.week_ending || "").slice(0, 10);
    const variant = String(r.variant || "");
    const share = Number(r.share);
    if (!week || !variant || !Number.isFinite(share)) continue;
    const created = String(r.creation_date || "").slice(0, 10);
    const key = `${week}|${variant}`;
    const cur = best.get(key);
    if (!cur || created > cur.created) {
      best.set(key, {
        week,
        variant,
        created,
        share: share * 100,
        lo: Number(r.share_lo) * 100,
        hi: Number(r.share_hi) * 100,
      });
    }
  }
  return [...best.values()];
}

// Builds the payload served by /variants. Returns null when no usable rows exist,
// so the caller can treat that as a failed fetch rather than serve an empty success.
export function buildVariantPayload(rows, who, fetchedAt) {
  const deduped = dedupeRows(rows);
  if (!deduped.length) return null;
  const latest = deduped.reduce((m, r) => (r.week > m ? r.week : m), "");
  const created = deduped.reduce((m, r) => (r.created > m ? r.created : m), "");
  const usaLatest = deduped
    .filter((r) => r.week === latest)
    .sort((a, b) => b.share - a.share)
    .slice(0, 10)
    .map(fmt);
  const pj21 = deduped
    .filter((r) => r.variant === "PJ.2.1")
    .sort((a, b) => (a.week < b.week ? -1 : a.week > b.week ? 1 : 0))
    .slice(-8)
    .map(fmt);
  return {
    source: "CDC variant proportions (US, empirical 4-week) + WHO variant listing",
    cdc_note:
      "Empirical share of sequenced virus over a 4-week period, not a Nowcast. " +
      "Variant shares only: no case counts, severity, hospitalisation or vaccine effectiveness.",
    fetched_at: fetchedAt,
    cdc_period_end: latest,
    cdc_created: created,
    usa_latest: usaLatest,
    pj21_series: pj21,
    who: who,
    stale: false,
  };
}
