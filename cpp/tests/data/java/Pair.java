package demo;

public record Pair(String left, int right) {
    int twice() {
        return right * 2;
    }
}
