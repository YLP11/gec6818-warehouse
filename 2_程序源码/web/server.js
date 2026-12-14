/*
 * 后仓云端看板 —— 无 AI 版静态服务
 * 运行：node server.js   （监听 $PORT，默认 3000）
 */
const http = require('http');
const fs = require('fs');
const path = require('path');

const PORT = process.env.PORT || 3000;

function json(res, code, obj) {
  const body = JSON.stringify(obj);
  res.writeHead(code, {
    'Content-Type': 'application/json; charset=utf-8',
    'Cache-Control': 'no-store'
  });
  res.end(body);
}

const server = http.createServer((req, res) => {
  const url = req.url.split('?')[0];

  /* 只放行首页, 避免 server.js 被下载 */
  if (req.method === 'GET' && (url === '/' || url === '/index.html')) {
    fs.readFile(path.join(__dirname, 'index.html'), (err, buf) => {
      if (err) { res.writeHead(500); return res.end('index.html missing'); }
      res.writeHead(200, {
        'Content-Type': 'text/html; charset=utf-8',
        'Cache-Control': 'no-cache'
      });
      res.end(buf);
    });
    return;
  }

  if (req.method === 'GET' && url === '/api/health') {
    return json(res, 200, { ok: true });
  }

  if (url === '/favicon.ico') { res.writeHead(204); return res.end(); }
  json(res, 404, { error: 'not found' });
});

server.listen(PORT, '0.0.0.0', () => {
  console.log('dashboard on http://0.0.0.0:' + PORT);
});
