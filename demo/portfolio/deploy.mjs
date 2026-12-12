import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { existsSync, readFileSync, readdirSync, writeFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { setTimeout as delay } from 'node:timers/promises';

const root = dirname(fileURLToPath(import.meta.url));
const target = JSON.parse(readFileSync(join(root, 'cloudflare.json'), 'utf8'));
const args = process.argv.slice(2);
assert(args.every(arg => ['--dry-run', '--verify-only'].includes(arg)), '仅支持 --dry-run 或 --verify-only');
assert(args.length <= 1, '请选择一种运行方式');
const dryRun = args.includes('--dry-run');
const verifyOnly = args.includes('--verify-only');
const digest = data => createHash('sha256').update(data).digest('hex');
const wrangler = join(root, 'node_modules/wrangler/bin/wrangler.js');
const env = { ...process.env, CLOUDFLARE_ACCOUNT_ID: target.account_id, WRANGLER_SEND_METRICS: 'false' };

function runNode(...command) {
  const result = spawnSync(process.execPath, command, { cwd: root, stdio: 'inherit' });
  if (result.error) throw result.error;
  assert.equal(result.status, 0, command.join(' ') + ' 未通过，未执行发布');
}

function runWrangler(command, capture = false) {
  assert(existsSync(wrangler), '请先在演示目录运行 npm ci，安装发布工具');
  const result = spawnSync(process.execPath, [wrangler, ...command, '--profile', target.auth_profile], {
    cwd: root,
    env,
    stdio: capture ? ['ignore', 'pipe', 'pipe'] : 'inherit',
    encoding: 'utf8'
  });
  if (result.error) throw result.error;
  if (result.status !== 0 && capture) {
    process.stdout.write(result.stdout || '');
    process.stderr.write(result.stderr || '');
  }
  assert.equal(result.status, 0, 'Cloudflare 命令未完成；首次使用请运行 npm run cf:login');
  return result.stdout;
}

async function verifyPublic(expectedHash) {
  let lastError;
  for (let attempt = 1; attempt <= 4; attempt++) {
    try {
      const response = await fetch(target.public_url, {
        cache: 'no-store',
        headers: { 'Cache-Control': 'no-cache', 'User-Agent': 'ThinCube-deployment-check/1.0' },
        signal: AbortSignal.timeout(15000)
      });
      assert.equal(response.status, 200, '公开网址返回 HTTP ' + response.status);
      const data = Buffer.from(await response.arrayBuffer());
      const actual = digest(data);
      assert.equal(actual, expectedHash, '线上页面与本地文件不一致，等待发布生效');
      return { anonymous_http_status: response.status, matches_local: true, bytes: data.length };
    } catch (error) {
      lastError = error;
      console.log(`公开访问校验 ${attempt}/4：${error.message}`);
      if (attempt < 4) await delay(attempt * 2000);
    }
  }
  throw new Error('公开访问校验未通过：' + lastError.message);
}

try {
  if (!verifyOnly) {
    for (const script of ['app.js', 'games.js', 'build.mjs', 'verify.mjs', 'deploy.mjs']) {
      runNode('--check', script);
    }
    runNode('build.mjs');
    runNode('verify.mjs');
  }
  assert.deepEqual(readdirSync(join(root, 'dist')), ['index.html'], '发布目录应仅包含独立首页');
  const hash = digest(readFileSync(join(root, 'dist/index.html')));
  console.log(`目标项目：${target.project_name}\n公开网址：${target.public_url}\n页面 SHA-256：${hash}`);

  if (dryRun) {
    console.log('本地发布检查通过，未连接 Cloudflare、未上传。');
    process.exit(0);
  }

  let productionBranch;
  let publishedDeployment;
  if (!verifyOnly) {
    // Read the existing production deployment rather than assuming the local Git branch.
    const projects = JSON.parse(runWrangler(['pages', 'project', 'list', '--json'], true));
    const project = projects.find(p => (p.name || p['Project Name']) === target.project_name);
    assert(project, '当前账号找不到现有项目，已停止；不会自动创建另一个站点');
    const deployments = JSON.parse(runWrangler([
      'pages', 'deployment', 'list', '--project-name', target.project_name,
      '--environment', 'production', '--json'
    ], true));
    const production = deployments.find(d => d.Environment === 'Production');
    productionBranch = production?.Branch;
    assert(productionBranch, '未能读取正式分支，已停止；不会发布到不确定的环境');
    console.log(`正式分支：${productionBranch}`);
    runWrangler([
      'pages', 'deploy', 'dist', '--project-name', target.project_name,
      '--branch', productionBranch, '--commit-dirty=true',
      '--commit-message', `ThinCube web demo ${hash.slice(0, 12)}`
    ]);
    // Confirm a new production deployment exists; a preview upload is not sufficient.
    for (let attempt = 1; attempt <= 3; attempt++) {
      const updated = JSON.parse(runWrangler([
        'pages', 'deployment', 'list', '--project-name', target.project_name,
        '--environment', 'production', '--json'
      ], true));
      const latest = updated.find(d => d.Environment === 'Production');
      if (latest?.Id && latest.Id !== production.Id && latest.Branch === productionBranch) {
        publishedDeployment = latest;
        break;
      }
      if (attempt < 3) await delay(attempt * 2000);
    }
    assert(publishedDeployment, '未确认新的正式部署，不能宣告发布完成；请检查 Cloudflare 项目状态');
  }

  const verification = await verifyPublic(hash);
  const recordPath = join(root, 'deployment.json');
  const previous = existsSync(recordPath) ? JSON.parse(readFileSync(recordPath, 'utf8')) : {};
  const record = {
    ...previous,
    provider: 'Cloudflare Pages',
    project_name: target.project_name,
    url: target.public_url,
    deployment_method: verifyOnly ? previous.deployment_method : 'Wrangler CLI (Direct Upload)',
    ...(productionBranch ? { production_branch: productionBranch } : {}),
    ...(publishedDeployment ? { deployment_id: publishedDeployment.Id, deployment_url: publishedDeployment.Deployment } : {}),
    asset_directory: 'dist',
    published_asset: 'index.html',
    sha256: hash,
    verified_at: new Date().toISOString(),
    verification: {
      ...(previous.sha256 === hash ? previous.verification : {}),
      ...verification
    }
  };
  writeFileSync(recordPath, JSON.stringify(record, null, 2) + '\n');
  console.log(`已验证公开访问，线上内容与本地一致：${target.public_url}`);
} catch (error) {
  console.error(error.message);
  process.exitCode = 1;
}
