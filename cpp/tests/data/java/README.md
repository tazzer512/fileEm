Compiled Java classes for `java_decompiler_test.cpp`, made from the sources here (written for these tests):

    javac -g -d out Sample.java Pair.java              # Sample.class, Sample$Color.class, Pair.class (JDK 25)
    javac -g:none --release 8 -d old Sample.java       # OldSample.class (renamed; its enum numbers: Sample$1.class)
