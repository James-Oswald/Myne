class Myne < Formula
  desc "Build HTML and printable mathematics from Lean 4 and LaTeX"
  homepage "https://james-oswald.github.io/Myne/"

  # BEGIN stable
  # END stable

  head do
    url "https://github.com/James-Oswald/Myne.git", branch: "main"
    depends_on "python@3.14" => :build

    resource "katex" do
      url "https://registry.npmjs.org/katex/-/katex-0.16.22.tgz"
      sha256 "e9e0d167db3175481cbadaff38e8d90b130f6a3ddb451a47e43c577fd511f365"
    end
  end

  def install
    if build.head?
      ENV.prepend_path "PATH", Formula["python@3.14"].opt_libexec/"bin"
      system "python3", "tools/embed_katex.py", "--package", resource("katex").cached_download
      system "make", "CC=#{ENV.cc}"
      bin.install "bin/myne"
    else
      bin.install "myne"
    end
  end

  test do
    (testpath/"main.lean").write "/-- @name First theorem -/\ntheorem exampleTrue : True := trivial\n"
    system bin/"myne", "-i", "main.lean", "-f", "html"
    assert_match "exampleTrue", (testpath/"out/html/index.html").read
  end
end
