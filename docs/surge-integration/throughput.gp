# Run with gnuplot -c throughput.gp trials.csv throughput.png.
set datafile separator ","
set print $Baseline
do for [size in "100 500 1000"] {
    stats ARG1 using (column(2) == int(size) && strcol(3) eq "baseline" ? column(6) : 1/0) nooutput
    print sprintf("%s,%f,%f,%f", size, STATS_mean, STATS_min, STATS_max)
}
set print $Paused
do for [size in "100 500 1000"] {
    stats ARG1 using (column(2) == int(size) && strcol(3) eq "paused" ? column(6) : 1/0) nooutput
    print sprintf("%s,%f,%f,%f", size, STATS_mean, STATS_min, STATS_max)
}
unset print

set terminal pngcairo size 1180,720 font "Liberation Sans,14" background "#FFFFFF"
set output ARG2
set title "Registration surge throughput\nMean across three trials · whiskers show the observed range" \
    font ",19" textcolor rgb "#172D40" offset 0,1
set xlabel "Number of registration requests"
set ylabel "Throughput (requests per second)"
set xrange [20:1080]
set yrange [0:*]
set xtics (100, 500, 1000)
set ytics 5
set tics nomirror out textcolor rgb "#273C51"
set border 3 linecolor rgb "#8191A1"
set grid ytics linecolor rgb "#DFE7EF"
set key bottom right spacing 1.4
set bars 1.5
set style line 1 linecolor rgb "#225E89" linewidth 2.6 pointtype 7 pointsize 1.45
set style line 2 linecolor rgb "#A74321" linewidth 2.6 pointtype 5 pointsize 1.45
plot $Baseline using 1:2:3:4 with yerrorbars ls 1 notitle, \
     $Paused using 1:2:3:4 with yerrorbars ls 2 notitle, \
     $Baseline using 1:2 with linespoints ls 1 title "Without pause", \
     $Paused using 1:2 with linespoints ls 2 title "With pause / resume"
unset output
