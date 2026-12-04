import http from 'node:http';
import net from 'node:net';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { exec } from 'node:child_process';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const HTTP_PORT = 7121;
const ADB_PORT = 7120;

let activeResponses = new Set();
let adbSocket = null;
let reconnectTimer = null;
let isConnected = false;

function connectToAdb() {
    if (adbSocket) return;

    console.log(`[Bridge] Connecting to Android via TCP 127.0.0.1:${ADB_PORT}...`);
    const s = net.connect({ host: '127.0.0.1', port: ADB_PORT });

    s.on('connect', () => {
        console.log('[Bridge] Connected to Android stream!');
        adbSocket = s;
        isConnected = true;
        broadcastStatus(true);
    });

    s.on('data', (chunk) => {
        for (const res of activeResponses) {
            try {
                res.write(chunk);
            } catch (err) {
                activeResponses.delete(res);
            }
        }
    });

    s.on('close', () => {
        console.log('[Bridge] Disconnected from Android. Reconnecting in 2s...');
        adbSocket = null;
        isConnected = false;
        broadcastStatus(false);
        scheduleReconnect();
    });

    s.on('error', (err) => {
        try { s.destroy(); } catch (_) {}
        adbSocket = null;
        isConnected = false;
        scheduleReconnect();
    });
}

function scheduleReconnect() {
    if (reconnectTimer) return;
    reconnectTimer = setTimeout(() => {
        reconnectTimer = null;
        connectToAdb();
    }, 2000);
}

function broadcastStatus(connected) {
    // Status update handling
}

const server = http.createServer((req, res) => {
    if (req.url === '/stream') {
        res.writeHead(200, {
            'Content-Type': 'application/octet-stream',
            'Transfer-Encoding': 'chunked',
            'Cache-Control': 'no-cache, no-transform',
            'Connection': 'keep-alive',
            'Access-Control-Allow-Origin': '*'
        });
        activeResponses.add(res);

        // Ping Android device to immediately emit an IDR keyframe
        if (adbSocket && isConnected) {
            try {
                adbSocket.write(Buffer.from([0x01]));
            } catch (_) {}
        }

        req.on('close', () => {
            activeResponses.delete(res);
        });
        return;
    }

    if (req.url === '/status') {
        res.writeHead(200, { 'Content-Type': 'application/json', 'Access-Control-Allow-Origin': '*' });
        res.end(JSON.stringify({ connected: isConnected }));
        return;
    }

    // Serve index.html
    const htmlPath = path.join(__dirname, 'index.html');
    fs.readFile(htmlPath, (err, data) => {
        if (err) {
            res.writeHead(500);
            res.end('Error loading receiver UI');
            return;
        }
        res.writeHead(200, { 'Content-Type': 'text/html' });
        res.end(data);
    });
});

server.listen(HTTP_PORT, () => {
    console.log(`[AROKING MIRROR 120] Instant Receiver ready at http://localhost:${HTTP_PORT}`);
    connectToAdb();

    // Auto-launch browser
    const url = `http://localhost:${HTTP_PORT}`;
    const startCmd = process.platform === 'win32'
        ? `start "" "${url}"`
        : `xdg-open "${url}"`;
    exec(startCmd);
});

