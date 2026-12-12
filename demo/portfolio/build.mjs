import { readFileSync, writeFileSync, mkdirSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = dirname(fileURLToPath(import.meta.url));
const read = (name) => readFileSync(join(root, name), 'utf8');
const html = read('index.html')
  .replace('<link rel="stylesheet" href="styles.css">', () => '<style>\n' + read('styles.css') + '\n</style>')
  .replace('<script src="games.js"></script>', () => '<script>\n' + read('games.js') + '\n</script>')
  .replace('<script src="app.js"></script>', () => '<script>\n' + read('app.js') + '\n</script>');
mkdirSync(join(root, 'dist'), { recursive: true });
writeFileSync(join(root, 'dist', 'index.html'), html);
console.log('已生成 dist/index.html：单文件，无外部依赖，可直接双击打开。');
