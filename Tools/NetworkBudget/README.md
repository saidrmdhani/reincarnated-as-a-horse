# Client network budget

Summarize the existing Paddock four-player gameplay CSV as client download and
upload rates. Unreal 5.9's `Replication/InRate` and `Replication/OutRate` are
net-driver bytes per second, averaged over approximately one-second intervals;
`NetConnection.cpp` includes its configured packet overhead. These are Unreal's
accounted rates, not a packet capture or a measurement of physical network usage.
They do not establish the traffic of every peer or the aggregate server load.

Enable collection **before** a capture. For the existing rendered Paddock stress
scenario, the runner can pass the additional console command through to clients:

```sh
python3 Tools/PaddockField/ride.py --stress --flags='-ExecCmds="net.EnableNetStats 1"'
```

This is a proposed capture command, not a validated measurement. It runs the
game, so use the normal project verification and performance coordination. The
runner prints the client CSV path and scenario revision to `build/paddock-*/result`.
Check that all four probe outcomes passed, the CSV corresponds to the rendered
client and the scene contains four active riders for the analyzed interval. Repeat
for other clients, different gameplay conditions, and a real online session;
do not infer four-player fairness from one rider. Historical captures with all-zero
rate counters are unmeasured; zero counters alone do not prove no traffic.

```sh
python3 Tools/NetworkBudget/report.py '/path/to/Profile.csv' --players 4
python3 Tools/NetworkBudget/report.py '/path/to/Profile.csv' --players 4 \
  --require-budget --download-budget-bytes-per-second 50000 \
  --upload-budget-bytes-per-second 20000
python3 -m unittest discover -s Tools/NetworkBudget -p 'test_*.py'
```

The 50,000 / 20,000 byte-per-second thresholds above are **illustrative**, not
approved targets or measured baselines. Choose budgets from actual player
connections and representative gameplay, including headroom, then pass them
explicitly. Flags use bytes per second, not bits per second. Without both
thresholds there is no budget pass claim; use `--require-budget` for a gate so
missing thresholds fail instead of producing a measurement-only report. With them,
exit status 1 means either sampled maximum exceeds its budget; status 2 means
the capture cannot be evaluated. The report rejects missing, invalid, short and
zero-only rate data in either direction. `--players` is an operator assertion,
not CSV validation.

The report discards the first two seconds by default and requires at least ten
more seconds; `--warmup-seconds` and `--min-seconds` adjust those values. It
weights rate samples by frame duration for the estimated mean and compares the
maximum sampled, roughly one-second rate with each budget. The sampled maximum
is not an instantaneous peak, and frame weighting is approximate because the
engine updates counters on real-time intervals while `FrameTime` is a frame
measurement. Partially overlapping intervals at capture boundaries can include
outside traffic. Do not add download and upload together or extrapolate to the
server. CSV event rows and fixed-length capture do not prove that all four
riders stayed connected throughout; validate that separately.
