import java.io.*;
import java.net.Socket;
import java.nio.charset.StandardCharsets;

/**
 * DONOS 客户端 (Java)
 *
 * 通过串口 (QEMU -serial tcp:...) 连接 DONOS 内核, 本地渲染终端:
 *   - 支持清屏 ESC[2J、光标定位 ESC[r;cH、清行 ESC[K、光标显隐 ESC[?25h/l
 *   - 键盘按键原样转发给内核 (方向键 / 退格 / 回车)
 *
 * 用法: java DonosClient [host] [port]
 */
public class DonosClient {

    // ---- 最小 ANSI 终端 -------------------------------------------------
    static final int ROWS = 30, COLS = 100;
    static final char[][] screen = new char[ROWS][COLS];
    static final int[] rowOf = new int[1];
    static final int[] colOf = new int[1];
    static boolean cursorVisible = true;

    static void clearScreen() {
        for (int y = 0; y < ROWS; y++)
            for (int x = 0; x < COLS; x++) screen[y][x] = ' ';
        rowOf[0] = colOf[0] = 0;
        System.out.print("\u001b[2J\u001b[H");
    }

    static void putChar(char c) {
        if (c == '\n') { rowOf[0]++; colOf[0] = 0; }
        else if (c == '\r') { colOf[0] = 0; }
        else if (c == '\b') { if (colOf[0] > 0) colOf[0]--; }
        else {
            if (rowOf[0] >= 0 && rowOf[0] < ROWS && colOf[0] >= 0 && colOf[0] < COLS)
                screen[rowOf[0]][colOf[0]] = c;
            colOf[0]++;
            if (colOf[0] >= COLS) { colOf[0] = 0; rowOf[0]++; }
        }
        if (rowOf[0] >= ROWS) scroll();
    }

    static void scroll() {
        for (int y = 1; y < ROWS; y++) System.arraycopy(screen[y], 0, screen[y - 1], 0, COLS);
        for (int x = 0; x < COLS; x++) screen[ROWS - 1][x] = ' ';
        rowOf[0] = ROWS - 1;
    }

    static void flushScreen() {
        StringBuilder sb = new StringBuilder(ROWS * (COLS + 1));
        sb.append("\u001b[H");
        for (int y = 0; y < ROWS; y++) {
            int last = COLS - 1;
            while (last >= 0 && screen[y][last] == ' ') last--;
            for (int x = 0; x <= last; x++) sb.append(screen[y][x]);
            sb.append("\u001b[K");
            if (y != ROWS - 1) sb.append("\r\n");
        }
        sb.append("\u001b[").append(rowOf[0] + 1).append(';').append(colOf[0] + 1).append('H');
        sb.append(cursorVisible ? "\u001b[?25h" : "\u001b[?25l");
        System.out.print(sb);
        System.out.flush();
    }

    /** 处理内核发来的字节流; 返回新状态 */
    static void feed(byte[] buf, int n) {
        String s = new String(buf, 0, n, StandardCharsets.UTF_8);
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c != 0x1B) { putChar(c); continue; }
            if (i + 1 >= s.length()) break;
            char k = s.charAt(++i);
            if (k != '[') continue;
            int j = i + 1;
            StringBuilder seq = new StringBuilder();
            while (j < s.length() && !Character.isLetter(s.charAt(j)) && s.charAt(j) != '?')
                seq.append(s.charAt(++j));
            while (j < s.length() && !Character.isLetter(s.charAt(j))) { seq.append(s.charAt(j)); j++; }
            if (j >= s.length()) break;
            char cmd = s.charAt(j);
            i = j;
            String params = seq.toString();
            if (params.startsWith("?")) {
                if (cmd == 'h') cursorVisible = true;
                else if (cmd == 'l') cursorVisible = false;
                continue;
            }
            if (cmd == 'J') { clearScreen(); continue; }
            if (cmd == 'K') {
                for (int x = colOf[0]; x < COLS; x++) screen[rowOf[0]][x] = ' ';
                continue;
            }
            if (cmd == 'H') {
                String[] p = params.isEmpty() ? new String[]{"1", "1"} : params.split(";");
                int r = p.length > 0 && !p[0].isEmpty() ? Integer.parseInt(p[0]) - 1 : 0;
                int col = p.length > 1 && !p[1].isEmpty() ? Integer.parseInt(p[1]) - 1 : 0;
                rowOf[0] = Math.max(0, Math.min(ROWS - 1, r));
                colOf[0] = Math.max(0, Math.min(COLS - 1, col));
            }
        }
    }

    // ---- 主循环 ---------------------------------------------------------
    public static void main(String[] args) throws Exception {
        String host = args.length > 0 ? args[0] : "127.0.0.1";
        int port = args.length > 1 ? Integer.parseInt(args[1]) : 4545;

        Socket sock = new Socket(host, port);
        sock.setTcpNoDelay(true);
        InputStream in = sock.getInputStream();
        OutputStream out = sock.getOutputStream();

        clearScreen();
        flushScreen();

        Thread reader = new Thread(() -> {
            byte[] buf = new byte[4096];
            try {
                int n;
                while ((n = in.read(buf)) > 0) {
                    feed(buf, n);
                    flushScreen();
                }
            } catch (IOException e) {
                System.out.println("\n[connection closed]");
            }
        });
        reader.setDaemon(true);
        reader.start();

        BufferedReader kb = new BufferedReader(new InputStreamReader(System.in));
        int ch;
        while ((ch = kb.read()) != -1) {
            if (ch == 3) break;                 // Ctrl-C 退出客户端
            if (ch == '\n') out.write('\r');
            else out.write(ch);
            out.flush();
        }
        sock.close();
    }
}
