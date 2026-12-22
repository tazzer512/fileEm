package demo;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.Reader;
import java.util.ArrayList;
import java.util.List;
import java.util.function.Function;

/** What tests/unit/java_decompiler_test.cpp decompiles; see README.md for how the .class files are made. */
public class Sample<T extends Comparable<T>> implements Runnable {
    enum Color { RED, GREEN, BLUE }

    private static final int LIMIT = 10;
    static final String NAME = "a\"b\n\u202e";
    private final List<String> names = new ArrayList<>();
    private int count = 5;

    public Sample(int n) {
        count = n;
    }

    @Override
    public void run() {
        for (int i = 0; i < LIMIT; i++) {
            if (i == 3) {
                continue;
            }
            if (i == 7) {
                break;
            }
            System.out.println("i=" + i + " " + count);
        }
    }

    static int sum(int[] values) {
        int total = 0;
        for (int v : values) {
            total += v;
        }
        return total;
    }

    static int grid(int[][] g) {
        int n = 0;
        outer:
        for (int i = 0; i < g.length; i++) {
            for (int j = 0; j < g[i].length; j++) {
                if (g[i][j] < 0) {
                    break outer;
                }
                n++;
            }
        }
        return n;
    }

    static String choose(String s) {
        switch (s) {
            case "a":
            case "b":
                return "ab";
            case "Aa":
                return "1";
            case "BB":
                return "2";
            default:
                return "none";
        }
    }

    int color(Color c) {
        switch (c) {
            case RED:
                return 1;
            case GREEN:
                count++;
            case BLUE:
                return 2;
        }
        return 0;
    }

    static int nestedSwitch(int a, int b) {
        switch (a) {
            case 1:
                return 10;
            case 2:
                switch (b) {
                    case 5:
                        return 20;
                }
        }
        return 0;
    }

    static String read(Reader in) throws IOException {
        try (BufferedReader r = new BufferedReader(in)) {
            StringBuilder sb = new StringBuilder();
            String line;
            while ((line = r.readLine()) != null) {
                sb.append(line).append('\n');
            }
            return sb.toString();
        }
    }

    int guarded(int x) {
        try {
            if (x == 0) {
                return 1;
            }
            x = 10 / x;
        } catch (ArithmeticException | NullPointerException e) {
            x = -1;
        } finally {
            count--;
        }
        return x;
    }

    static int everyTurn(int n) {
        int r = 0;
        while (true) {
            try {
                r += n;
                if (r > 50) {
                    return r;
                }
                if (r == 13) {
                    break;
                }
            } finally {
                n++;
            }
        }
        return -r;
    }

    void locked(Object o) {
        synchronized (o) {
            count++;
        }
    }

    Function<Integer, Integer> adder(int k) {
        names.forEach(System.out::println);
        return x -> x + k;
    }

    static boolean unordered(double a, double b) {
        if (!(a < b)) {
            return true;
        }
        return a >= b;
    }

    static String pick(boolean a, boolean b, int x) {
        return a && b ? "both" : a || x > 3 ? "one" : "none";
    }

    void all(List<? extends T> items) {
        for (T t : items) {
            if (t != null) {
                names.add(t.toString());
            }
        }
        assert !items.isEmpty() : "empty";
    }
}
