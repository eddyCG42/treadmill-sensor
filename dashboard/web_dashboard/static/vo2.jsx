// VO2 mask: live strip on the run screen, VO2 screen (mask checks + start of
// the graded test), and the post-test result with the Nolio confirmation.
// No animation and no polling of its own: everything comes from /api/state,
// the full result (chart series) is fetched once when the result opens.

const { useState: useStateV, useEffect: useEffectV } = React;

const fmt1 = (v) => (v == null || isNaN(v) ? '--' : Number(v).toFixed(1).replace('.', ','));
const fmtKmh = (v) => fmt1(v);
const fmtMmSs = (s) => {
  s = Math.max(0, Math.round(s || 0));
  return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, '0')}`;
};

function vo2StatusProps(vo2) {
  if (!vo2 || !vo2.connected) return { color: TOKENS.textFaint, value: '' };
  if (vo2.st === 'err' || vo2.st === 'leak') return { color: TOKENS.red, pulse: true, value: vo2.st === 'leak' ? 'FUITE' : 'ERR' };
  if (vo2.st === 'warmup' || vo2.st === 'cal') return { color: TOKENS.amber, pulse: true, value: vo2.st === 'cal' ? 'CAL' : 'CHAUFFE' };
  return { color: TOKENS.green, value: vo2.vo2_rel > 0 ? fmt1(vo2.vo2_rel) : '' };
}

// ---------- RUN SCREEN STRIP ----------
function Vo2Strip({ vo2 }) {
  const p = vo2.protocol;
  const alert = vo2.alert;
  const small = { fontSize: 10, color: TOKENS.textFaint, letterSpacing: 1, fontWeight: 700 };
  const val = (v, unit, color = TOKENS.text) => (
    <span style={{ fontSize: 26, fontWeight: 800, color, fontVariantNumeric: 'tabular-nums' }}>
      {v}<span style={{ fontSize: 11, color: TOKENS.textDim, fontWeight: 600, marginLeft: 3 }}>{unit}</span>
    </span>
  );
  return (
    <Panel style={{ height: 64, padding: '6px 12px', display: 'flex', alignItems: 'center', gap: 16,
                    borderColor: alert ? TOKENS.red : TOKENS.border, flexShrink: 0 }}>
      {p ? (
        <div style={{ display: 'flex', alignItems: 'center', gap: 12, minWidth: 0, flex: 1.3 }}>
          <div>
            <div style={small}>{p.phase === 'warmup' ? 'ÉCHAUFFEMENT' : `PALIER ${p.stage}`}</div>
            <div style={{ fontSize: 26, fontWeight: 800, color: p.speed_ok ? TOKENS.green : TOKENS.red, fontVariantNumeric: 'tabular-nums' }}>
              {fmtKmh(p.target_kmh)}<span style={{ fontSize: 11, color: TOKENS.textDim, marginLeft: 3 }}>km/h · {fmt1(p.grade)} %</span>
            </div>
          </div>
          <div style={{ textAlign: 'right', marginLeft: 'auto' }}>
            <div style={small}>PUIS {fmtKmh(p.next_kmh)} DANS</div>
            <div style={{ fontSize: 26, fontWeight: 800, color: p.next_in_s <= 5 ? TOKENS.amber : TOKENS.text, fontVariantNumeric: 'tabular-nums' }}>
              {fmtMmSs(p.next_in_s)}
            </div>
          </div>
        </div>
      ) : (
        <div style={{ ...small, flex: 1 }}>VO₂ · SUIVI</div>
      )}
      {alert ? (
        <div style={{ flex: 1.2, color: TOKENS.red, fontWeight: 800, fontSize: 16 }}>⚠ {alert}</div>
      ) : (
        <div style={{ display: 'flex', gap: 16, alignItems: 'baseline', flex: 1.2, justifyContent: 'flex-end' }}>
          <div><div style={small}>VO₂</div>{val(fmt1(vo2.vo2_rel), 'mL/kg/min', TOKENS.blue)}</div>
          <div><div style={small}>VE</div>{val(Math.round(vo2.ve || 0), 'L/min')}</div>
          {vo2.rer != null && <div><div style={small}>RER</div>{val(vo2.rer.toFixed(2).replace('.', ','), '')}</div>}
        </div>
      )}
    </Panel>
  );
}

// ---------- VO2 SCREEN (from the idle screen) ----------
function Vo2Screen({ vo2, onClose, onStartTest, onCalO2, onLeakTest, onShowResult, onNolioSync, note }) {
  const ok = vo2.connected && vo2.st === 'ok';
  const leakTxt = vo2.leak === true ? 'étanche ✓' : vo2.leak === false ? 'FUITE ✗' : 'à faire';
  const row = (label, value, color = TOKENS.text) => (
    <div style={{ display: 'flex', justifyContent: 'space-between', fontSize: 15, padding: '3px 0' }}>
      <span style={{ color: TOKENS.textDim }}>{label}</span>
      <span style={{ color, fontWeight: 700, fontVariantNumeric: 'tabular-nums' }}>{value}</span>
    </div>
  );
  const r = vo2.result;
  return (
    <div style={{ flex: 1, display: 'flex', flexDirection: 'column', padding: 14, gap: 12 }}>
      <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
        <span style={{ fontSize: 20, fontWeight: 800, letterSpacing: 2 }}>MASQUE VO₂</span>
        <Btn color="ghost" size="sm" onClick={onClose}>← RETOUR</Btn>
      </div>
      <div style={{ display: 'grid', gridTemplateColumns: '1fr 1fr', gap: 12, flex: 1 }}>
        <Panel style={{ padding: 12 }}>
          <Label>ÉTAT</Label>
          {row('Masque', vo2.connected ? `connecté (${vo2.transport})` : 'non détecté', vo2.connected ? TOKENS.green : TOKENS.red)}
          {row('Capteurs', vo2.connected ? ({ ok: 'prêts', warmup: 'chauffe O₂…', cal: 'calibration…', leak: 'fuite', err: vo2.msg || 'erreur' }[vo2.st] || vo2.st) : '--',
               ok ? TOKENS.green : TOKENS.amber)}
          {row('Étanchéité', leakTxt, vo2.leak === true ? TOKENS.green : vo2.leak === false ? TOKENS.red : TOKENS.amber)}
          {row('FeO₂ / FeCO₂', vo2.connected ? `${fmt1(vo2.feo2)} / ${vo2.feco2 != null ? vo2.feco2.toFixed(2) : '--'} %` : '--')}
          {row('Poids', `${fmt1(vo2.mass_kg)} kg`)}
          {row('Nolio', vo2.nolio.configured ? (vo2.nolio.synced_at ? 'profil synchronisé' : 'configuré') : 'non configuré',
               vo2.nolio.configured ? TOKENS.green : TOKENS.textFaint)}
          <div style={{ display: 'flex', gap: 8, marginTop: 10 }}>
            <Btn color="neutral" size="md" onClick={onCalO2} disabled={!vo2.connected} style={{ flex: 1 }}>CAL O₂</Btn>
            <Btn color="neutral" size="md" onClick={onLeakTest} disabled={!vo2.connected} style={{ flex: 1 }}>ÉTANCHÉITÉ</Btn>
            {vo2.nolio.configured && <Btn color="ghost" size="md" onClick={onNolioSync}>⟳ NOLIO</Btn>}
          </div>
        </Panel>
        <Panel style={{ padding: 12, display: 'flex', flexDirection: 'column' }}>
          <Label>TEST PROGRESSIF</Label>
          <div style={{ fontSize: 14, color: TOKENS.textDim, lineHeight: 1.5, marginTop: 6, flex: 1 }}>
            Échauffement libre, puis paliers d'une minute à partir de 8 km/h, +0,5 km/h par palier.
            Le tableau affiche la vitesse à régler et le compte à rebours. Va jusqu'à l'épuisement,
            puis PAUSE → STOP → SAUVER : l'analyse se lance toute seule.
          </div>
          {r && r.ok && (
            <Btn color="ghost" size="md" onClick={onShowResult} style={{ marginBottom: 8 }}>
              DERNIER RÉSULTAT · {fmt1(r.vo2max_rel || r.vo2peak_rel)} mL/kg/min
            </Btn>
          )}
          <Btn color="blue" size="xl" onClick={onStartTest} disabled={!ok} style={{ height: 72, letterSpacing: 2 }}>
            ▶ DÉMARRER LE TEST
          </Btn>
          {note && <div style={{ fontSize: 12, color: TOKENS.amber, marginTop: 6, textAlign: 'center' }}>{note}</div>}
        </Panel>
      </div>
    </div>
  );
}

// ---------- RESULT ----------
function Vo2Chart({ series, sv1, sv2 }) {
  if (!series || series.length < 3) return null;
  const W = 360, H = 150, pad = 4;
  const t0 = series[0][0], t1 = series[series.length - 1][0];
  const maxV = Math.max(...series.map(s => s[1])) * 1.05 || 1;
  const maxE = Math.max(...series.map(s => s[2])) * 1.05 || 1;
  const x = (t) => pad + (W - 2 * pad) * (t - t0) / Math.max(t1 - t0, 1);
  const line = (i, max) => series.map(s => `${x(s[0]).toFixed(1)},${(H - pad - (H - 2 * pad) * s[i] / max).toFixed(1)}`).join(' ');
  const mark = (sv, color) => sv && (
    <line x1={x(sv.t_s)} x2={x(sv.t_s)} y1={0} y2={H} stroke={color} strokeDasharray="4 3" strokeWidth="1.5" />
  );
  return (
    <svg width={W} height={H} style={{ background: TOKENS.bgInset, borderRadius: 8 }}>
      <polyline points={line(2, maxE)} fill="none" stroke={TOKENS.textFaint} strokeWidth="1.5" />
      <polyline points={line(1, maxV)} fill="none" stroke={TOKENS.blue} strokeWidth="2" />
      {mark(sv1, TOKENS.green)}
      {mark(sv2, TOKENS.amber)}
      <text x={6} y={14} fill={TOKENS.blue} fontSize="11">VO₂</text>
      <text x={40} y={14} fill={TOKENS.textFaint} fontSize="11">VE</text>
    </svg>
  );
}

function Vo2Result({ vo2, onClose, onNolioConfirm, onNolioDismiss }) {
  const r = vo2.result || {};
  const [full, setFull] = useStateV(null);
  useEffectV(() => {
    let stop = false;
    fetch('/api/vo2/result', { cache: 'no-store' }).then(x => x.json()).then(j => { if (!stop) setFull(j); }).catch(() => {});
    return () => { stop = true; };
  }, [r.csv]);
  const n = vo2.nolio || {};
  const crit = r.criteria || {};
  const critTxt = (v) => v === true ? '✓' : v === false ? '✗' : '–';
  const thr = (name, sv, color) => (
    <tr style={{ color }}>
      <td style={{ fontWeight: 800, padding: '2px 8px 2px 0' }}>{name}</td>
      {sv ? <>
        <td>{sv.hr} bpm</td><td>{fmtKmh(sv.speed_kmh)} km/h</td><td>{sv.pace}/km</td>
        <td>{fmt1(sv.vo2_rel)}</td><td>{sv.pct_vo2max} %</td>
      </> : <td colSpan={5} style={{ color: TOKENS.textFaint }}>non détecté</td>}
    </tr>
  );
  const headline = r.kind === 'test'
    ? (r.vo2max_rel ? 'VO₂max' : 'VO₂pic (critères max non atteints)')
    : 'VO₂ pic de la séance';
  return (
    <div style={{ position: 'absolute', inset: 0, background: TOKENS.bg, zIndex: 50, display: 'flex', flexDirection: 'column', padding: 14, gap: 10 }}>
      <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
        <span style={{ fontSize: 18, fontWeight: 800, letterSpacing: 2 }}>RÉSULTAT VO₂ {r.kind === 'test' ? '· TEST' : '· SUIVI'}</span>
        <div style={{ display: 'flex', gap: 8 }}>
          {r.csv && <a href={`/api/vo2/csv?name=${encodeURIComponent(r.csv)}`} download
                       style={{ color: TOKENS.textDim, fontSize: 13, alignSelf: 'center' }}>CSV ⤓</a>}
          <Btn color="ghost" size="sm" onClick={onClose}>FERMER</Btn>
        </div>
      </div>
      {!r.ok ? (
        <div style={{ color: TOKENS.amber, fontSize: 18, marginTop: 30, textAlign: 'center' }}>{r.error || 'Analyse indisponible'}</div>
      ) : (
        <div style={{ display: 'grid', gridTemplateColumns: '1fr 360px', gap: 12, flex: 1, minHeight: 0 }}>
          <div style={{ display: 'flex', flexDirection: 'column', gap: 8, minWidth: 0 }}>
            <div style={{ display: 'flex', alignItems: 'baseline', gap: 10 }}>
              <span style={{ fontSize: 13, color: TOKENS.textDim }}>{headline}</span>
              <span style={{ fontSize: 44, fontWeight: 800, color: TOKENS.blue }}>{fmt1(r.vo2max_rel || r.vo2peak_rel)}</span>
              <span style={{ fontSize: 13, color: TOKENS.textDim }}>mL/kg/min · {fmt1(r.mass_kg)} kg</span>
            </div>
            {r.kind === 'test' && (
              <div style={{ fontSize: 13, color: TOKENS.textDim }}>
                Plateau {critTxt(crit.plateau)} · FC {r.hr_peak} {critTxt(crit.hr)} · RER {r.rer_peak != null ? r.rer_peak.toFixed(2) : '--'} {critTxt(crit.rer)}
                {' · '}{r.stages_completed} paliers, dernier {fmtKmh(r.last_stage_speed_kmh)} km/h
              </div>
            )}
            {r.kind === 'test' && (
              <table style={{ fontSize: 13, borderCollapse: 'collapse', fontVariantNumeric: 'tabular-nums' }}>
                <tbody>
                  <tr style={{ color: TOKENS.textFaint, fontSize: 11 }}>
                    <td></td><td>FC</td><td>Vitesse</td><td>Allure</td><td>VO₂</td><td>%max</td>
                  </tr>
                  {thr('SV1', r.sv1, TOKENS.green)}
                  {thr('SV2', r.sv2, TOKENS.amber)}
                </tbody>
              </table>
            )}
            {r.kind !== 'test' && (r.steady || []).map((s, i) => (
              <div key={i} style={{ fontSize: 13, color: TOKENS.textDim }}>
                {fmtKmh(s.speed_kmh)} km/h ({s.pace}/km) · VO₂ {fmt1(s.vo2_rel)} · FC {s.hr} · économie <b style={{ color: TOKENS.text }}>{s.economy_ml_kg_km}</b> mL/kg/km
              </div>
            ))}
            {r.acsm_ratio != null && (
              <div style={{ fontSize: 12, color: r.acsm_warning ? TOKENS.amber : TOKENS.textFaint }}>
                Contrôle ACSM : {Math.round(r.acsm_ratio * 100)} % de la valeur prédite{r.acsm_warning ? ' · vérifie la calibration' : ''}
              </div>
            )}
            {n.pending && (
              <Panel style={{ padding: 10, display: 'flex', alignItems: 'center', gap: 10, marginTop: 'auto', borderColor: TOKENS.blue }}>
                <div style={{ flex: 1, fontSize: 14 }}>
                  Enregistrer <b>{fmt1(n.pending.value)}</b> mL/kg/min dans ta VO₂max Nolio ({n.pending.date}) ?
                </div>
                <Btn color="blue" size="md" onClick={onNolioConfirm} disabled={n.busy || !n.configured}>ENVOYER</Btn>
                <Btn color="ghost" size="md" onClick={onNolioDismiss} disabled={n.busy}>NON</Btn>
              </Panel>
            )}
            {(n.msg || (n.pending && !n.configured)) && (
              <div style={{ fontSize: 12, color: TOKENS.textDim }}>{n.msg || 'Nolio non configuré sur le Pi (~/nolio_config.json)'}</div>
            )}
          </div>
          <div style={{ display: 'flex', flexDirection: 'column', gap: 6 }}>
            <Vo2Chart series={full && full.series} sv1={r.sv1} sv2={r.sv2} />
            {r.zones && r.zones.map((z, i) => (
              <div key={i} style={{ fontSize: 12, color: TOKENS.textDim }}>
                <b style={{ color: TOKENS.text }}>{z.name}</b>{' '}
                {z.hr_min ? `${z.hr_min}` : '<'}{z.hr_max ? `${z.hr_min ? '–' : ''}${z.hr_max}` : '+'} bpm
              </div>
            ))}
            {r.threshold_method && <div style={{ fontSize: 11, color: TOKENS.textFaint }}>Méthode : {r.threshold_method}</div>}
          </div>
        </div>
      )}
    </div>
  );
}

Object.assign(window, { Vo2Strip, Vo2Screen, Vo2Result, vo2StatusProps });
