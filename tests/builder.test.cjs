const assert = require('node:assert/strict');
const {once} = require('node:events');
const {test} = require('node:test');
const {createBuilder} = require('../tools/serve-builder.cjs');

const repo = 'demo/private-build';
const token = 'Bearer test_token_for_mock_api_only';
const zip = Buffer.alloc(22);
zip.writeUInt32LE(0x04034b50);

async function withBuilder(context, fetcher) {
  const server = createBuilder({fetcher});
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  context.after(() => new Promise(resolve => server.close(resolve)));
  return 'http://127.0.0.1:' + server.address().port;
}

test('local page transfers the uploaded ZIP, dispatches Actions and returns the ROM artifact', async t => {
  let buildId;
  let uploaded = false;
  const base = await withBuilder(t, async (url, options) => {
    assert.equal(options.headers.authorization, token);
    assert.equal(options.headers['x-github-api-version'], '2026-03-10');
    const at = new URL(url);
    const resource = at.pathname.replace('/repos/' + repo, '');
    if (!resource) return Response.json({private: true, default_branch: 'main'});
    if (resource === '/actions/workflows/build-rom.yml') return Response.json({state: 'active'});
    if (resource === '/releases') {
      const release = JSON.parse(options.body);
      assert.equal(release.draft, true);
      buildId = release.tag_name.slice('miami-input-'.length);
      assert.match(buildId, /^[0-9a-f-]{36}$/);
      return Response.json({
        id: 128,
        upload_url: 'https://uploads.github.com/repos/' + repo + '/releases/128/assets{?name,label}',
      }, {status: 201});
    }
    if (resource === '/releases/128/assets') {
      assert.equal(at.origin, 'https://uploads.github.com');
      assert.equal(at.searchParams.get('name'), 'assets.zip');
      const chunks = [];
      for await (const chunk of options.body) chunks.push(chunk);
      assert.deepEqual(Buffer.concat(chunks), zip);
      uploaded = true;
      return Response.json({id: 129}, {status: 201});
    }
    if (resource === '/actions/workflows/build-rom.yml/dispatches') {
      assert.equal(uploaded, true);
      assert.deepEqual(JSON.parse(options.body), {ref: 'main', inputs: {build_id: buildId, release_id: '128'}});
      return Response.json({workflow_run_id: 130});
    }
    if (resource === '/actions/runs/130') return Response.json({status: 'completed', conclusion: 'success'});
    if (resource === '/actions/runs/130/artifacts') return Response.json({
      artifacts: [{name: 'Miami-Street-View-DSi', id: 131, expired: false}],
    });
    assert.fail('Unexpected GitHub request ' + url);
  });

  const page = await fetch(base + '/index.html5');
  assert.match(page.headers.get('content-type'), /^text\/html/);
  const html = await page.text();
  assert.match(html, /type="file"/);
  assert.match(html, /Gangstar Miami Vindication v1\.0\.6 cho Android/);
  assert.match(html, /không cần APK/);
  assert.match(html, /Cốt truyện và nhiệm vụ gốc chưa chạy trên DSi/);
  assert.doesNotMatch(html, /campaign\.json/);
  assert.equal(await (await fetch(base + '/index.html')).text(), html);
  const submitted = await fetch(base + '/api/build?repo=' + repo, {
    method: 'POST', headers: {authorization: token, origin: base}, body: zip,
  });
  assert.equal(submitted.status, 202);
  assert.equal((await submitted.json()).id, '130');

  const status = await fetch(base + '/api/status?repo=' + repo + '&run=130', {headers: {authorization: token}});
  assert.equal((await status.json()).artifact, 'https://github.com/' + repo + '/actions/runs/130/artifacts/131');
});

test('a remote origin and a public repository cannot transfer input', async t => {
  let calls = 0;
  const base = await withBuilder(t, async () => {
    ++calls;
    return Response.json({private: false, default_branch: 'main'});
  });
  const rejected = await fetch(base + '/api/build?repo=' + repo, {
    method: 'POST', headers: {authorization: token, origin: 'https://example.org'}, body: zip,
  });
  assert.equal(rejected.status, 403);
  assert.equal(calls, 0);
  const publicRepo = await fetch(base + '/api/build?repo=' + repo, {
    method: 'POST', headers: {authorization: token, origin: base}, body: zip,
  });
  assert.equal(publicRepo.status, 400);
  assert.equal(calls, 1);
});
