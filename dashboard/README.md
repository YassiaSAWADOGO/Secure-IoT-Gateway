# Dashboard (Node-RED)

Live view of the sensor data published by `node1`, built with Node-RED and FlowFuse Dashboard 2.0.

![Dashboard: temperature and humidity gauges, light curve](img/dashboard.png)

## Security design

The dashboard is one more MQTT client, so it gets the same treatment as the others.

- **Its own identity.** A client certificate with `CN=dashboard`, signed by the lab CA (`gateway/tools/gen-pki.sh`). It connects over mutual TLS and verifies the broker certificate.
- **Read-only access.** The broker ACL only allows it to read:

  ```
  user dashboard
  topic read sensors/#
  ```

  Checked with MQTT v5, a publish attempt with this certificate is refused with reason code 135 (Not authorized). A compromised dashboard cannot inject fake readings.
- **Editor not exposed.** By default Node-RED listens on every interface with no authentication, so anyone on the network could edit the flows and run commands. Here it only listens on `127.0.0.1`, and the editor is reached through an SSH tunnel.
- **No secrets in Git.** `flows.json` only holds the paths to the certificates. The keys stay in `~/embarque/pki`, and `flows_cred.json` is never committed.

## Run it

Node-RED 5 needs Node.js 22.9 or later. Node.js 24 was installed from the official archive in the user's home, after checking its SHA-256 against `SHASUMS256.txt`. Node-RED runs as a normal user, not root.

```
mkdir -p ~/nodered && cd ~/nodered
npm install node-red @flowfuse/node-red-dashboard
cp <repo>/dashboard/flows.json ~/nodered/flows.json
npx node-red --userDir ~/nodered -D uiHost=127.0.0.1
```

From the workstation, open an SSH tunnel, then browse to `http://127.0.0.1:1880/dashboard/gateway`:

```
ssh -L 1880:127.0.0.1:1880 <user>@<vm>
```

## Flow

`mqtt in` (`sensors/#`, mTLS) → `switch` on `msg.topic` → two gauges (temperature, humidity) and a line chart (light).

Gauge colors follow simple thresholds: humidity turns orange at 65 % and red at 80 %.

## Limits

- The dashboard is a live view, not a history: messages published while Node-RED restarts are not shown. Keeping a history would need a database or a persistent MQTT session.
- Node-RED encrypts stored credentials with a generated key; setting an explicit `credentialSecret` in `settings.js` is still to do.
