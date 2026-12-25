import javax.tools.ToolProvider;
class Build {
    public static void main(String[] args) {
        System.exit(ToolProvider.getSystemJavaCompiler().run(null, null, null, args));
    }
}
