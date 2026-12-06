import { execFile } from 'node:child_process';
import crypto from 'node:crypto';
import fs from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import { promisify } from 'node:util';

const execFileAsync = promisify(execFile);

async function resolveBinary() {
  const bundled = path.join(process.cwd(), 'api', 'bin', 'bondpx');
  const tmpBin = path.join(os.tmpdir(), 'bondpx-linux-x64');
  try {
    await fs.access(bundled, fs.constants.X_OK);
    return bundled;
  } catch {
    try {
      await fs.access(tmpBin, fs.constants.X_OK);
      return tmpBin;
    } catch {
      await fs.copyFile(bundled, tmpBin);
      await fs.chmod(tmpBin, 0o755);
      return tmpBin;
    }
  }
}

export default async function handler(req, res) {
  if (req.method !== 'GET' && req.method !== 'POST') {
    res.status(405).json({ ok: false, error: 'Method not allowed' });
    return;
  }

  const runDir = path.join(os.tmpdir(), `bondpx-${crypto.randomUUID()}`);
  try {
    await fs.mkdir(runDir, { recursive: true });
    const dataDir = path.join(process.cwd(), 'data');

    let body = {};
    if (req.method === 'POST') {
      body = typeof req.body === 'string' ? JSON.parse(req.body || '{}') : (req.body || {});
    }

    const bondsCsv = body.bondsCsv ?? await fs.readFile(path.join(dataDir, 'bonds.csv'), 'utf8');
    const marketCsv = body.marketCsv ?? await fs.readFile(path.join(dataDir, 'market.csv'), 'utf8');
    const holidaysCsv = body.holidaysCsv ?? await fs.readFile(path.join(dataDir, 'holidays.csv'), 'utf8');
    const demandCsv = body.demandCsv ?? await fs.readFile(path.join(dataDir, 'demand.csv'), 'utf8');

    const bondsPath = path.join(runDir, 'bonds.csv');
    const marketPath = path.join(runDir, 'market.csv');
    const holidaysPath = path.join(runDir, 'holidays.csv');
    const demandPath = path.join(runDir, 'demand.csv');
    const outCsvPath = path.join(runDir, 'results.csv');

    await Promise.all([
      fs.writeFile(bondsPath, bondsCsv, 'utf8'),
      fs.writeFile(marketPath, marketCsv, 'utf8'),
      fs.writeFile(holidaysPath, holidaysCsv, 'utf8'),
      fs.writeFile(demandPath, demandCsv, 'utf8'),
    ]);

    const interp = (body.interp === 'cubic' || req.query?.interp === 'cubic') ? 'cubic' : 'loglinear';
    const args = ['price', '--bonds', bondsPath, '--interp', interp, '--out', outCsvPath, '--json', '-'];
    if (marketCsv.trim().length > 0) args.push('--market', marketPath);
    if (holidaysCsv.trim().length > 0) args.push('--holidays', holidaysPath);
    if (demandCsv.trim().length > 0) args.push('--demand', demandPath);
    const settle = body.settle || req.query?.settle;
    if (settle && /^\d{4}-\d{2}-\d{2}$/.test(settle)) args.push('--settle', settle);
    const krdId = body.krdId || req.query?.krdId;
    if (krdId) args.push('--krd', String(krdId));

    const binPath = await resolveBinary();
    const { stdout } = await execFileAsync(binPath, args, {
      timeout: 8000,
      maxBuffer: 12 * 1024 * 1024,
    });
    const csv = await fs.readFile(outCsvPath, 'utf8');
    const result = JSON.parse(stdout);

    res.setHeader('Cache-Control', 'no-store');
    res.status(200).json({
      ok: true,
      runtime: 'C++20 static x86_64-linux-musl',
      result,
      csv,
    });
  } catch (err) {
    res.status(400).json({
      ok: false,
      error: err?.stderr || err?.message || 'Pricing engine execution failed',
    });
  } finally {
    await fs.rm(runDir, { recursive: true, force: true }).catch(() => {});
  }
}
