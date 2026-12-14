const fs = require('node:fs/promises');
const http = require('node:http');
const path = require('node:path');
const {randomUUID} = require('node:crypto');
const {spawn} = require('node:child_process');

const loopback = '127.0.0.1';
const api = 'https://api.github.com';
const workflow = 'build-rom.yml';
const maxZip = 2 * 1024 ** 3 - 1;
const positiveId = value => /^[1-9][0-9]{0,19}$/.test(String(value ?? ''));

class Problem extends Error {
  constructor(status, message) {
    super(message);
    this.status = status;
  }
}

function requestIdentity(req, url) {
  const repo = url.searchParams.get('repo')?.trim();
  const token = (req.headers.authorization ?? '').match(/^Bearer ([A-Za-z0-9_]{20,255})$/)?.[1];
  if (!repo || !/^[A-Za-z0-9-]+\/[A-Za-z0-9_.-]+$/.test(repo) || repo.split('/').includes('..') ||
      repo.split('/').includes('.')) throw new Problem(400, 'Nhập repository theo dạng chủ-sở-hữu/tên-repo.');
  if (!token) throw new Problem(400, 'Nhập GitHub token có quyền build trên repository đã chọn.');
  return {repo, token};
}

async function openZip(req) {
  const size = Number(req.headers['content-length']);
  if (!Number.isSafeInteger(size) || size < 22 || size > maxZip) {
    throw new Problem(400, 'Chọn một ZIP dữ liệu hợp lệ, nhỏ hơn 2 GiB.');
  }
  const iterator = req[Symbol.asyncIterator]();
  const prefix = [];
  let bytes = 0;
  while (bytes < 4) {
    const next = await iterator.next();
    if (next.done) throw new Problem(400, 'ZIP rỗng hoặc bị cắt.');
    prefix.push(next.value);
    bytes += next.value.length;
  }
  const head = Buffer.concat(prefix, bytes);
  if (head.readUInt32LE(0) !== 0x04034b50) throw new Problem(400, 'Chọn ZIP dữ liệu Gangstar Miami Vindication v1.0.6 cho Android.');
  return {
    size,
    stream: (async function* () {
      yield head;
      while (true) {
        const next = await iterator.next();
        if (next.done) break;
        yield next.value;
      }
    })(),
  };
}

function headersFor(token, extra) {
  return {
    authorization: 'Bearer ' + token,
    accept: 'application/vnd.github+json',
    'x-github-api-version': '2026-03-10',
    'user-agent': 'Miami-DSi-Builder',
    ...extra,
  };
}

async function github(fetcher, token, endpoint, options = {}) {
  const {headers, ...params} = options;
  let response;
  try {
    response = await fetcher(endpoint, {
      redirect: 'error',
      signal: AbortSignal.timeout(25 * 60 * 1000),
      ...params,
      headers: headersFor(token, headers),
    });
  } catch (error) {
    if (error instanceof Problem) throw error;
    const problem = new Problem(502, 'Mất kết nối với GitHub. Kiểm tra mạng rồi thử lại.');
    problem.unknownOutcome = true;
    throw problem;
  }
  if (!response.ok) {
    await response.body?.cancel();
    const status = response.status;
    if (status === 401 || status === 403 || status === 404) {
      throw new Problem(400, `GitHub trả về ${status}. Kiểm tra repository, token, quyền Contents và Actions.`);
    }
    throw new Problem(502, `GitHub trả về lỗi ${status}.`);
  }
  return response.status === 204 ? null : response.json();
}

function postJson(value) {
  return {method: 'POST', headers: {'content-type': 'application/json'}, body: JSON.stringify(value)};
}

async function submit(fetcher, req, repo, token) {
  const zip = await openZip(req);
  const endpoint = `${api}/repos/${repo}`;
  const metadata = await github(fetcher, token, endpoint);
  if (!metadata.private) {
    throw new Problem(400, 'Dùng repository riêng tư để ZIP dữ liệu và ROM đầu ra chỉ nằm trong phạm vi người được cấp quyền.');
  }
  const buildWorkflow = await github(fetcher, token, `${endpoint}/actions/workflows/${workflow}`);
  if (buildWorkflow.state !== 'active') throw new Problem(400, 'Workflow build-rom.yml chưa được bật.');
  const buildId = randomUUID();
  const draft = await github(fetcher, token, `${endpoint}/releases`, postJson({
    tag_name: `miami-input-${buildId}`,
    name: `Miami DSi input ${buildId}`,
    draft: true,
    target_commitish: metadata.default_branch,
  }));
  if (!positiveId(draft.id)) throw new Problem(502, 'Không nhận được mã draft release từ GitHub.');
  try {
    const upload = new URL(draft.upload_url.replace(/\{.*$/, ''));
    if (upload.origin !== 'https://uploads.github.com' ||
        upload.pathname.toLowerCase() !== `/repos/${repo}/releases/${draft.id}/assets`.toLowerCase() ||
        upload.username || upload.password) throw new Problem(502, 'GitHub trả về địa chỉ upload không hợp lệ.');
    upload.searchParams.set('name', 'assets.zip');
    await github(fetcher, token, upload.href, {
      method: 'POST', duplex: 'half', body: zip.stream,
      headers: {'content-type': 'application/zip', 'content-length': String(zip.size)},
    });
  } catch (error) {
    await github(fetcher, token, `${endpoint}/releases/${draft.id}`, {method: 'DELETE'}).catch(() => {});
    throw error;
  }

  let run;
  try {
    run = await github(fetcher, token, `${endpoint}/actions/workflows/${workflow}/dispatches`, postJson({
      ref: metadata.default_branch,
      inputs: {build_id: buildId, release_id: String(draft.id)},
    }));
  } catch (error) {
    if (!error.unknownOutcome) {
      await github(fetcher, token, `${endpoint}/releases/${draft.id}`, {method: 'DELETE'}).catch(() => {});
    }
    throw error;
  }
  const runId = positiveId(run?.workflow_run_id) ? String(run.workflow_run_id) : null;
  const actions = `https://github.com/${repo}/actions`;
  return {id: runId, url: runId ? `${actions}/runs/${runId}` : actions, buildId};
}

function respond(res, code, payload) {
  res.writeHead(code, {'content-type': 'application/json; charset=utf-8', 'cache-control': 'no-store'});
  res.end(JSON.stringify(payload));
}

function createBuilder({fetcher = fetch, page = path.join(__dirname, '..', 'index.html5')} = {}) {
  return http.createServer({requestTimeout: 25 * 60 * 1000}, async (req, res) => {
    const origin = `http://${loopback}:${req.socket.localPort}`;
    // A page on another origin can neither read an API response nor send a credentialed command.
    if (req.headers.host !== `${loopback}:${req.socket.localPort}` ||
        (req.headers.origin && req.headers.origin !== origin)) {
      respond(res, 403, {error: 'Yêu cầu phải đến từ trang build cục bộ.'});
      return;
    }
    try {
      const url = new URL(req.url, origin);
      if (req.method === 'GET' && ['/', '/index.html', '/index.html5'].includes(url.pathname)) {
        const html = await fs.readFile(page);
        res.writeHead(200, {
          'content-type': 'text/html; charset=utf-8', 'cache-control': 'no-store',
          'x-content-type-options': 'nosniff', 'referrer-policy': 'no-referrer',
          'content-security-policy': "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'; form-action 'none'; base-uri 'none'",
        });
        res.end(html);
      } else if (req.method === 'POST' && url.pathname === '/api/build') {
        const {repo, token} = requestIdentity(req, url);
        respond(res, 202, await submit(fetcher, req, repo, token));
      } else if (req.method === 'GET' && url.pathname === '/api/status') {
        const {repo, token} = requestIdentity(req, url);
        const runId = url.searchParams.get('run');
        if (!positiveId(runId)) throw new Problem(400, 'Mã build không hợp lệ.');
        const run = await github(fetcher, token, `${api}/repos/${repo}/actions/runs/${runId}`);
        const runLink = `https://github.com/${repo}/actions/runs/${runId}`;
        let artifact = null;
        if (run.conclusion === 'success') {
          const list = await github(fetcher, token, `${api}/repos/${repo}/actions/runs/${runId}/artifacts`);
          const found = list.artifacts.find(item => item.name === 'Miami-Street-View-DSi' && !item.expired);
          if (found && positiveId(found.id)) artifact = `${runLink}/artifacts/${found.id}`;
        }
        respond(res, 200, {status: run.status, conclusion: run.conclusion, url: runLink, artifact});
      } else {
        respond(res, 404, {error: 'Không tìm thấy trang.'});
      }
    } catch (error) {
      if (!res.writableEnded) {
        respond(res, error.status ?? 500, {error: error instanceof Problem ? error.message : 'Trình build gặp lỗi.'});
      }
      if (!req.complete) req.resume();
    }
  });
}

function launch(url) {
  const command = process.platform === 'win32' ? 'rundll32.exe' : process.platform === 'darwin' ? 'open' : 'xdg-open';
  const args = process.platform === 'win32' ? ['url.dll,FileProtocolHandler', url] : [url];
  const child = spawn(command, args, {detached: true, stdio: 'ignore', windowsHide: true});
  child.on('error', () => console.log('Mở địa chỉ trên trong trình duyệt.'));
  child.unref();
}

if (require.main === module) {
  const requested = process.argv.indexOf('--port');
  const port = requested >= 0 ? Number(process.argv[requested + 1]) : 0;
  if (!Number.isSafeInteger(port) || port < 0 || port > 65535) throw new Error('Invalid HTTP port');
  const server = createBuilder();
  server.listen(port, loopback, () => {
    const url = `http://${loopback}:${server.address().port}/index.html5`;
    console.log(`Miami DSi Builder: ${url}`);
    if (process.argv.includes('--open')) launch(url);
  });
}

module.exports = {createBuilder};
