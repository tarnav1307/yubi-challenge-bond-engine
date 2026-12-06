import fs from 'node:fs/promises';
import path from 'node:path';

export default async function handler(req, res) {
  try {
    const dataDir = path.join(process.cwd(), 'data');
    const [bondsCsv, marketCsv, holidaysCsv, demandCsv] = await Promise.all([
      fs.readFile(path.join(dataDir, 'bonds.csv'), 'utf8'),
      fs.readFile(path.join(dataDir, 'market.csv'), 'utf8'),
      fs.readFile(path.join(dataDir, 'holidays.csv'), 'utf8'),
      fs.readFile(path.join(dataDir, 'demand.csv'), 'utf8'),
    ]);
    res.setHeader('Cache-Control', 'no-store');
    res.status(200).json({ ok: true, bondsCsv, marketCsv, holidaysCsv, demandCsv });
  } catch (err) {
    res.status(500).json({ ok: false, error: err?.message || 'Failed to read sample data' });
  }
}
