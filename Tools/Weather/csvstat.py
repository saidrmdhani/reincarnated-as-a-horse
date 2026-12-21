"""Summarise an Unreal CSV profile: frame time per second of capture and the worst 80-frame window."""
import csv, sys
csv.field_size_limit(sys.maxsize)
path = sys.argv[1]
cols = sys.argv[2].split(",") if len(sys.argv) > 2 else ["FrameTime", "GameThreadTime", "RenderThreadTime", "GPUTime", "RHIThreadTime"]
rows = []
with open(path, newline="", errors="replace") as f:
    r = csv.DictReader(f)
    names = {c.strip(): c for c in r.fieldnames}
    for row in r:
        if (row.get("EVENTS") or "").strip() in ("EVENTS", "[HasHeaderRowAtEnd]"):
            break
        try:
            rows.append({c: float(row[names[c]]) for c in cols if c in names} | {"ev": row.get("EVENTS", "")})
        except ValueError:
            pass
rows = rows[60:]
t = 0; bucket = []; sec = 0
print("sec  " + "  ".join(f"{c[:10]:>10}" for c in cols) + "  max")
for row in rows:
    bucket.append(row); t += row["FrameTime"]
    if t >= 1000 * (sec + 1):
        avg = {c: sum(b[c] for b in bucket if c in b) / len(bucket) for c in cols}
        print(f"{sec:3d}  " + "  ".join(f"{avg[c]:10.2f}" for c in cols) + f"  {max(b['FrameTime'] for b in bucket):6.1f} {' '.join(set(b['ev'] for b in bucket if b['ev']))[:60]}")
        bucket = []; sec += 1
ft = [r["FrameTime"] for r in rows]
w = sum(ft[:80]); worst = (w, 0)
for i in range(80, len(ft)):
    w += ft[i] - ft[i - 80]
    worst = max(worst, (w, i - 79))
print(f"worst 80-frame window {worst[0]:.1f} ms starting frame {worst[1]} (~{sum(ft[:worst[1]])/1000:.1f}s)")
